# Third-party components

RE-100R is built with the following libraries. They are downloaded at build time by CMake
(`FetchContent`) and are not stored in this repository, except the Inter font files.

| Component | Version | License | Use |
|---|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) | 8.0.18-security | AGPLv3 **or** commercial JUCE licence | GUI, audio devices, file formats |
| [Rubber Band Library](https://breakfastquay.com/rubberband/) | 4.0.0 | GPL v2 or later **or** commercial licence | "Pro", "Transient" and "Classic" engines |
| [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) | 1.3.x (pinned commit) | MIT | "Fast" engine |
| [Signalsmith Linear](https://github.com/Signalsmith-Audio/linear) | 0.6.6 | MIT | FFT for Signalsmith Stretch |
| [Inter](https://github.com/rsms/inter) font | 4.0 | SIL Open Font License 1.1 | UI typeface (`Resources/fonts`) |
| [VST 3 SDK](https://github.com/steinbergmedia/vst3sdk) (bundled with JUCE) | as in JUCE 8.0.18 | MIT | VST3 plugin |

VST is a registered trademark of Steinberg Media Technologies GmbH.

## What this means for distribution

* As long as the program is built with the open-source licences of JUCE (AGPLv3) and Rubber Band
  (GPL v2+), any binary you **distribute** must be released under the **AGPLv3** with full source code.
  Private/internal use has no such obligation.
* To sell a closed-source product you need a commercial JUCE licence **and** a commercial
  Rubber Band licence (or remove the Rubber Band engines and keep only Signalsmith Stretch, which is MIT).
