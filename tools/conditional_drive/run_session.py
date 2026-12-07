"""Launch the local trainer for one capture session and keep a log across app restarts."""

import contextlib
import json
import os
from pathlib import Path
import sys
import traceback


def run(folder):
    with (folder / "training.lock").open("a+b") as lock:
        try:
            if os.name == "nt":
                import msvcrt
                lock.seek(0)
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            return  # A trainer already owns this session.
        session = json.loads((folder / "session.json").read_text(encoding="utf-8-sig"))
        names = session.get("controls") or ["Gain", "Tone"]
        model = folder / (session.get("model") or "Drive.nam")
        if model.exists():
            return
        with (folder / "training.log").open("w", encoding="utf-8", buffering=1) as log:
            with contextlib.redirect_stdout(log), contextlib.redirect_stderr(log):
                try:
                    print("Loading trainer...", flush=True)
                    from train import knobs, main
                    main([str(folder), str(model), "--session", str(folder / "session.json")])
                    results = json.loads(model.read_text(encoding="utf-8"))["metadata"]["holdout_esr"]
                    for point in results:
                        position = " / ".join(f"{name} {value:.0%}" for name, value in zip(names, knobs(point["setting"])))
                        print(f"{position}   녹음 대비 오차 에너지 {point['esr']:.2%}")
                    print(f"{model.name} 저장 완료")
                except BaseException:
                    traceback.print_exc()
                    return 1
    return 0


if __name__ == "__main__":
    sys.exit(run(Path(sys.argv[1])))
