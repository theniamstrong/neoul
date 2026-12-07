"""Train one NAM LSTM on mono guitar, Gain and Tone. See README.md."""

import argparse
import json
import os
import re
import tempfile
from dataclasses import dataclass
from pathlib import Path

import numpy as np
import torch
from scipy.io import wavfile
from scipy.spatial import Delaunay
from torch import nn


def knobs(label):
    match = re.fullmatch(r"g(\d+(?:\.\d+)?)_t(\d+(?:\.\d+)?)", label.strip(), re.I)
    if not match or max(map(float, match.groups())) > 10:
        raise ValueError(f"Expected g0_t5 or g7.5_t2.5 on a 0–10 scale, got {label!r}")
    return tuple(float(s) / 10 for s in match.groups())


def read_mono(path):
    rate, x = wavfile.read(path)
    if rate != 48000 or x.ndim != 1:
        raise ValueError(f"{path}: expected a mono 48 kHz WAV")
    if x.dtype.kind == "i":
        x = x.astype(np.float32) / float(2 ** (8 * x.dtype.itemsize - 1))
    elif x.dtype.kind == "f":
        x = x.astype(np.float32, copy=False)
    else:
        raise ValueError(f"{path}: expected signed PCM or floating-point samples")
    if not np.isfinite(x).all():
        raise ValueError(f"{path}: invalid samples")
    return x


@dataclass
class Take:
    dry: np.ndarray
    wet: np.ndarray
    controls: tuple
    label: str

    def __post_init__(self):
        self.energy = max(float(np.mean(np.square(self.wet), dtype=np.float64)), 1e-8)


def load_takes(args):
    takes, inputs, calibration = [], {}, None
    if args.session:
        manifest = json.loads(args.session.read_text(encoding="utf-8-sig"))
        plan, accepted = manifest["settings"], manifest["accepted"]
        if len(accepted) != len(plan) or not plan or len(set(accepted)) != len(plan):
            raise ValueError("Finish every position in the capture session before training")
        args.pedal, args.holdout = manifest["pedal"], manifest["holdout"]
        args.control_names = manifest.get("controls") or ["Gain", "Tone"]
        args.fixed = manifest.get("fixed", {})
        paths = [args.session.parent / name / "capture.json" for name in accepted]
    else:
        paths = sorted(args.captures.rglob("capture.json"))
    for index, path in enumerate(paths):
        meta = json.loads(path.read_text(encoding="utf-8-sig"))
        if args.session and (meta["pedal"] != args.pedal or meta["setting"] != plan[index]):
            raise ValueError(f"{path}: accepted capture differs from session plan")
        if meta["pedal"] != args.pedal:
            continue
        setting = meta["setting"]
        point = knobs(setting)
        checks = meta["checks"]
        if checks.get("passed") is not True or checks.get("clippedSamples", 0):
            raise ValueError(f"{path}: capture checks failed")
        delay = checks.get("latencySamples", args.latency)
        if not isinstance(delay, int):
            raise ValueError(f"{path}: supply measured --latency for a take without timing blips")
        levels = meta.get("levels", {})
        setup = (meta.get("device"), meta.get("testLevelDb"), levels.get("namInputLevelDbu"),
                 levels.get("namOutputLevelDbu"), meta.get("testOutput"), meta.get("returnInput"))
        if calibration is not None and setup != calibration:
            raise ValueError(f"{path}: device or recording calibration changed across settings")
        calibration = setup
        source = args.input or (args.session.parent / "input.wav" if args.session else Path(meta["inputFile"]))
        if source not in inputs:
            inputs[source] = read_mono(source)
        dry, wet = inputs[source], read_mono(path.with_name("output.wav"))
        if len(dry) != len(wet) or len(wet) - abs(delay) < args.window + args.warmup:
            raise ValueError(f"{path}: dry and return must be the same length and long enough to align")
        n = len(dry) - abs(delay)
        dry, wet = dry[max(0, -delay):][:n], wet[max(0, delay):][:n]
        if np.max(np.abs(wet)) < 1e-6:
            raise ValueError(f"{path}: silent return")
        takes.append(Take(dry, wet, point, setting))
    held = set(map(knobs, args.holdout))
    train = [t for t in takes if t.controls not in held]
    test = [t for t in takes if t.controls in held]
    if {t.controls for t in test} != held:
        raise ValueError("Missing a requested holdout setting")
    points = np.array(sorted({t.controls for t in train}))
    if len(points) < 3 or np.linalg.matrix_rank(points - points[0]) < 2:
        raise ValueError("Need training captures at multiple Gain and Tone positions")
    if (Delaunay(points).find_simplex(list(held)) < 0).any():
        raise ValueError("Holdouts must be inside the recorded training range to measure interpolation")
    return train, test, calibration


class Drive(nn.Module):
    def __init__(self, hidden, input_scale=1., output_scale=1.):
        super().__init__()
        self.memory = nn.LSTM(3, hidden, batch_first=True)
        self.head = nn.Linear(hidden, 1)
        self.register_buffer("input_scale", torch.tensor([input_scale, 1., 1.]))
        self.output_scale = output_scale
        # Start with both fast clipping responses and memory for audio-band filters.
        with torch.no_grad():
            times = torch.logspace(0.15, 2.15, hidden)
            forget_bias = torch.logit(torch.exp(-1 / times))
            self.memory.bias_hh_l0.zero_()
            self.memory.bias_ih_l0[:hidden].copy_(-forget_bias)
            self.memory.bias_ih_l0[hidden:2 * hidden].copy_(forget_bias)

    def forward(self, x, state=None):
        features, state = self.memory(x * self.input_scale, state)
        return self.head(features).squeeze(-1) / self.output_scale, state


def batch(takes, count, length, rng, device):
    x = np.empty((count, length, 3), dtype=np.float32)
    y = np.empty((count, length), dtype=np.float32)
    energy = np.empty(count, dtype=np.float32)
    for i, index in enumerate(rng.integers(len(takes), size=count)):
        take = takes[index]
        pos = rng.integers(len(take.dry) - length + 1)
        x[i, :, 0] = take.dry[pos:pos + length]
        x[i, :, 1:] = take.controls
        y[i] = take.wet[pos:pos + length]
        energy[i] = take.energy
    return tuple(torch.from_numpy(a).to(device) for a in (x, y, energy))


@torch.inference_mode()
def measure(model, take, device):
    state = None
    error, energy = 0., 0.
    for pos in range(0, len(take.dry), 12000):
        dry = take.dry[pos:pos + 12000]
        x = np.empty((len(dry), 3), dtype=np.float32)
        x[:, 0], x[:, 1:] = dry, take.controls
        predicted, state = model(torch.from_numpy(x).to(device)[None], state)
        wet = take.wet[pos:pos + len(dry)].astype(np.float64)
        error += np.sum((wet - predicted[0].cpu().numpy()) ** 2)
        energy += np.sum(wet ** 2)
    return float(error / max(energy, 1e-20))


def export(model, args, calibration, test_results):
    layer, head = model.memory, model.head
    weights = [torch.cat((layer.weight_ih_l0 * model.input_scale, layer.weight_hh_l0), 1),
               layer.bias_ih_l0 + layer.bias_hh_l0, layer.bias_ih_l0.new_zeros(2 * layer.hidden_size),
               head.weight / model.output_scale, head.bias / model.output_scale]
    meta = {"name": args.pedal, "neoul_controls": ["gain", "tone"], "holdout_esr": test_results,
            "neoul_control_names": getattr(args, "control_names", None) or ["Gain", "Tone"]}
    if getattr(args, "fixed", None):
        meta["neoul_fixed_controls"] = args.fixed
    for key, val in zip(("input_level_dbu", "output_level_dbu"), calibration[2:]):
        if val is not None:
            meta[key] = val
    data = {"version": "0.5.4", "architecture": "LSTM", "sample_rate": 48000, "metadata": meta,
            "config": {"num_layers": 1, "input_size": 3, "in_channels": 3, "out_channels": 1,
                       "hidden_size": layer.hidden_size},
            "weights": torch.cat([w.detach().flatten() for w in weights]).cpu().tolist()}
    blob = json.dumps(data, ensure_ascii=False, allow_nan=False, separators=(",", ":"))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as out:
        temp = Path(out.name)
    try:
        temp.write_text(blob + "\n", encoding="utf-8")
        if os.name == "nt":
            temp.rename(args.output)
        else:
            os.link(temp, args.output)
    finally:
        temp.unlink(missing_ok=True)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("captures", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--pedal")
    p.add_argument("--holdout", nargs="+", metavar="gX_tY")
    p.add_argument("--session", type=Path, help="use only the accepted takes in a guided capture")
    p.add_argument("--input", type=Path, help="relocated original dry WAV")
    p.add_argument("--latency", type=int, help="fallback measured return delay in samples")
    p.add_argument("--steps", type=int, default=9000)
    p.add_argument("--hidden", type=int, default=24)
    p.add_argument("--batch", type=int, default=32)
    p.add_argument("--window", type=int, default=256)
    p.add_argument("--warmup", type=int, default=96)
    p.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    args = p.parse_args(argv)
    if not args.session and not (args.pedal and args.holdout):
        p.error("supply --session or both --pedal and --holdout")
    if min(args.steps, args.hidden, args.batch, args.window) < 1 or args.warmup < 0:
        p.error("invalid training dimensions")
    if args.output.exists():
        p.error(f"output already exists: {args.output}")
    torch.manual_seed(437)
    rng = np.random.default_rng(437)
    torch.set_num_threads(4)
    train, test, cal = load_takes(args)
    dry_rms = np.sqrt(np.mean([np.mean(t.dry ** 2, dtype=np.float64) for t in train]))
    wet_rms = np.sqrt(np.mean([t.energy for t in train]))
    model = Drive(args.hidden, float(.25 / max(dry_rms, .01)), float(.2 / wet_rms)).to(args.device)
    opt = torch.optim.Adam(model.parameters(), lr=.003)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, args.steps, eta_min=.0003)
    print(f"{len(train)} training takes, {len(test)} held out, {args.device}", flush=True)
    for step in range(args.steps):
        x, y, energy = batch(train, args.batch, args.window + args.warmup, rng, args.device)
        prediction, _ = model(x)
        y = y[:, args.warmup:]
        residual = prediction[:, args.warmup:] - y
        loss = (residual.square().mean(dim=1) / energy).mean()
        opt.zero_grad(set_to_none=True)
        loss.backward()
        nn.utils.clip_grad_norm_(model.parameters(), 2.)
        opt.step()
        sched.step()
        if (step + 1) % 500 == 0:
            print(f"{step + 1}/{args.steps} train ESR {loss.item():.5f}", flush=True)
    results = [{"setting": t.label, "esr": measure(model.eval(), t, args.device)} for t in test]
    print(json.dumps(results), flush=True)
    export(model, args, cal, results)


if __name__ == "__main__":
    main()
