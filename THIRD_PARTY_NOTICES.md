# Third-party software in neoul

neoul itself is licensed under the GNU Affero General Public License v3 (see `LICENSE.md`). It is built with the
following software, each under its own licence. The full licence texts come with each project's source, linked here.

| Software | Used for | Licence |
| --- | --- | --- |
| [JUCE](https://github.com/juce-framework/JUCE) | application framework, audio, plug-in hosting, the window | GNU AGPL v3 (`external/JUCE/LICENSE.md`) |
| VST3 SDK (inside JUCE) | hosting VST3 plug-ins | MIT, Steinberg Media Technologies GmbH (`external/JUCE/modules/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt`) |
| [NeuralAmpModelerCore](https://github.com/sdatkinson/NeuralAmpModelerCore) | playing NAM captures | MIT, Steven Atkinson (`external/NeuralAmpModelerCore/LICENSE`) |
| [Eigen](https://eigen.tuxfamily.org) (inside NeuralAmpModelerCore) | maths for NAM | MPL 2.0 (`external/NeuralAmpModelerCore/Dependencies/eigen/COPYING.MPL2`) |
| [nlohmann/json](https://github.com/nlohmann/json) (inside NeuralAmpModelerCore) | reading NAM files | MIT |
| [Microsoft Edge WebView2 SDK](https://www.nuget.org/packages/Microsoft.Web.WebView2) | showing the HTML screen | BSD-style, Microsoft Corporation (downloaded by CMake with the package) |
| Microsoft Visual C++ runtime (in the install package) | running the program | Microsoft Visual C++ Redistributable licence |

Third-party plug-ins and NAM captures that a player loads into neoul are not part of neoul and keep their own terms.
