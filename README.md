# Fondo

[![Build and test](https://github.com/kradih/omarchy-fondo/actions/workflows/test.yml/badge.svg)](https://github.com/kradih/omarchy-fondo/actions/workflows/test.yml)

Replace your webcam background with a generated landscape in real time. Fondo is a native Qt Quick app for Omarchy. It can publish the result as a **720p PipeWire camera** or show a clean window for screen sharing.

![Fondo using a sample portrait, a sunset over a mountain lake, and GPU processing](docs/fondo.png)

The screenshot uses a [public domain NASA portrait of Eileen Collins](https://scikit-image.org/docs/0.20.x/api/skimage.data.html#skimage.data.astronaut) in demo mode.

## Quick start

If Fondo is installed, press **Super + Space**, type **Fondo**, and press **Enter**. You can also run `fondo` in a terminal.

1. Choose a **Camera**. Fondo lists the video inputs available to Qt Multimedia, including built-in cameras and USB webcams.
2. Choose a **Processor**. Select **CPU** or a specific **GPU**. You can change processors while the camera is running.
3. Pick **Peaks**, **Aurora**, **Dunes**, or **City**. Click **New variation** to generate another version of that scene.
4. Click **Start camera**. Check your framing and the live frame rate. To switch cameras, stop capture, select the other camera, and start again.

### Use it in a call

Turn on **Virtual camera** after the preview goes live. In the calling app, open the video input menu and select **Fondo**. Keep the Fondo window open during the call. Stopping capture also removes the virtual camera.

If Fondo is missing, reopen the app's camera menu or restart the calling app with the virtual camera already enabled. Apps that only read V4L2 devices may never list a PipeWire camera. In that case, press **F** and share the Fondo window. **Esc** brings the controls back.

### Generate an image from a description

**From text** uses the optional Fantasi command-line app with a running image model. Try *A quiet reading room overlooking a Japanese garden, soft morning light, empty room*. The result appears under **Custom**. Fantasi keeps its PNG in `~/Pictures/Generated`.

On Omarchy, run `omarchy models status` to see which model is active. If you have an image model installed, start it with `omarchy models start <recipe>`. Check available GPU memory before switching models. The four built-in scenes work offline without Fantasi or a separate model service.

## Build and install

The current build targets **Linux x86-64**. It uses C++17, CMake, Qt 6.9 or newer, libpipewire, libyuv and libjpeg-turbo 3. GPU inference needs a working Vulkan driver for the selected device.

On Omarchy, install any missing build dependencies.

```sh
omarchy pkg add base-devel git cmake qt6-base qt6-declarative qt6-multimedia \
  qt6-multimedia-ffmpeg qt6-svg qt6-wayland libpipewire libyuv libjpeg-turbo \
  vulkan-icd-loader
```

Build and install into your user account.

```sh
git clone https://github.com/kradih/omarchy-fondo.git
cd omarchy-fondo
bin/test
cmake --install build --prefix "$HOME/.local"
fondo
```

If your shell does not include `~/.local/bin` in its search path, launch `~/.local/bin/fondo` directly. To try the app without installing it, run `./build/fondo`.

The first build downloads the segmentation model, ONNX Runtime, ncnn, the pnnx converter and the demo portrait. CMake verifies their SHA-256 hashes. The application embeds both model formats and installs its inference libraries under the chosen prefix. The build downloads stay in `build/`.

### Try it without a webcam

```sh
./build/fondo --demo build/astronaut.png
```

Click **Start camera**. In demo mode, the specified picture is the only input. You can compare processors, cycle through scenes and try the virtual camera without opening a physical camera.

## Shortcuts

| Key | Action |
| --- | --- |
| Space | Start or stop the camera |
| 1–4 | Select a built-in scene |
| R | Generate another variation |
| T | Open the text prompt |
| M | Mirror the person in the preview and output |
| V | Toggle the PipeWire camera |
| F or double-click the preview | Toggle Clean view |
| Esc | Exit Clean view or close a dialog |
| ? | Show the shortcut list |
| Q | Quit |

## How it works

Fondo fits each input to a 1280 × 720 frame. [MediaPipe Selfie Segmentation](https://github.com/google-ai-edge/mediapipe/blob/master/docs/solutions/selfie_segmentation.md) estimates which pixels belong to a person. The CPU path runs the model with ONNX Runtime. The GPU path runs the same model through ncnn and Vulkan on the device you choose. CPU code smooths the mask and combines the person with the current background.

The processor control applies to segmentation. Fantasi manages its own model separately. Fondo initially selects the highest-rated Vulkan device reported by ncnn, or the CPU when no hardware GPU is available. If GPU inference fails, Fondo reports the error and tries the CPU. A busy GPU can be slower than the CPU. Use the live frame rate to compare.

Fondo processes one frame at a time and skips new frames while busy to keep latency low. The virtual camera offers I420 video at 1280 × 720 and a nominal 30 fps. Actual frame delivery depends on the camera and system load.

## Privacy and limitations

- Capture and virtual output start off. Fondo processes camera frames locally in memory and does not record video or audio.
- Virtual output makes the composite available to local PipeWire clients. **From text** passes your prompt to Fantasi. Camera frames stay out of that request.
- Segmentation can miss hair, fast-moving hands, or objects. Check the preview before sharing anything sensitive.
- Fondo skips incomplete MJPEG frames. If the preview stutters, try another camera, a direct USB connection, or a different processor.
- If the camera list is empty, check device permissions and close other apps using the camera. If only CPU appears, check your Vulkan driver.

## Development

`bin/test` builds the application and runs offscreen Qt tests. They cover scene generation, portrait segmentation, device switching, a simulated Fantasi response, shortcuts and the real QML window. The suite compares available hardware GPUs with CPU output. It never opens a physical camera.

To explicitly test **every attached camera** locally, use the separate hardware check. It opens each camera briefly and reports processed frame counts without writing pictures or publishing a stream.

```sh
cmake --build build --target fondo_cameras
QT_QPA_PLATFORM=offscreen ./build/fondo_cameras
```

## License

Fondo is released under the [MIT License](LICENSE). See [third-party notices](share/NOTICE) for the model, conversion and runtime licenses.
