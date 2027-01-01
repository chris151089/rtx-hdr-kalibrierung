# RTX Video HDR Calibration

A Windows tool that helps you set up NVIDIA RTX Video HDR. It sends test images through the driver's HDR filter, measures the output in nits and shows which values to enter in the NVIDIA App.

![Comparison step: target and actual RTX output side by side](docs/compare.png)

The tool only reads your NVIDIA settings. It does not change the driver or the registry.

The user interface is available in English and German. It follows the Windows language and can be switched at the bottom left.

## Download

Get `RTX-HDR-Kalibrierung.exe` from the [latest release](https://github.com/chris151089/rtx-hdr-kalibrierung/releases/latest). No installation is needed. Your target values are saved in `Kalibrierung.ini` next to the program.

The file is not digitally signed, so Windows SmartScreen may show a warning the first time you run it. You can also build it yourself, see below.

## How it works

1. **Peak brightness**: move the slider until the diamond in the bright square just disappears. That is the limit of your display.
2. **Middle grey**: set the overall brightness using an HDR scene (approximate preview).
3. **Compare**: enter the values in the NVIDIA App under *System → Video → HDR*. The tool compares the target with the measured output and suggests values for contrast and saturation.

## Requirements

- NVIDIA RTX graphics card with RTX Video HDR, enabled in the NVIDIA App
- HDR display, with HDR enabled in Windows
- To build: Visual Studio with the C++ tools and the Windows SDK

So far tested only with a GeForce RTX 5070 on Windows 10.

## Building

```
bauen.bat
```

This creates `RTX-HDR-Kalibrierung.exe`. No other libraries are needed.

## Command line

| Command | Effect |
|---|---|
| `RTX-HDR-Kalibrierung.exe --measure` | Prints the current settings and the measured curve as text |
| `RTX-HDR-Kalibrierung.exe --image file.png 3 1280 800` | Saves one page of the tool (0 to 3) as a PNG |

Add `--lang en` or `--lang de` to choose the language.

## Limitations

- The tool measures the signal from the graphics card, not the light from the display. That would require a measuring device.
- Access to the filter and the registry values is not officially documented by NVIDIA and may change with a driver update.
- The driver appears to grant RTX Video HDR to only one program at a time. If a video with RTX HDR is playing in a browser or player, the tool waits until the filter is free and then measures automatically.
- The driver may limit the output. On the test system, a setting of 1500 nits produced about 1000 nits.

This is not an NVIDIA product. NVIDIA and RTX are trademarks of NVIDIA Corporation.

## License

[MIT](LICENSE)
