# Fondo

[![Build and test](https://github.com/kradih/omarchy-fondo/actions/workflows/test.yml/badge.svg)](https://github.com/kradih/omarchy-fondo/actions/workflows/test.yml)

Replace your webcam background with a generated landscape in real time. Fondo is a native Qt Quick app for Omarchy. It can send 720p video to **Google Meet in Chromium** through V4L2, publish a PipeWire camera, or show a clean window for screen sharing.

![Fondo using a sample portrait, a sunset over a mountain lake, and GPU processing](docs/fondo.png)

The screenshot uses a [public domain NASA portrait of Eileen Collins](https://scikit-image.org/docs/0.20.x/api/skimage.data.html#skimage.data.astronaut) in demo mode.

## Quick start

If Fondo is installed, press **Super + Space**, type **Fondo**, and press **Enter**. You can also run `fondo` in a terminal.

1. Choose a **Camera**. Fondo lists the video inputs available to Qt Multimedia, including built-in cameras and USB webcams.
2. Choose a **Processor**. Select **CPU** or a specific **GPU**. Choose a **Quality** mode. You can change both while the camera is running.
3. Pick **Peaks**, **Aurora**, **Dunes**, or **City**. Click **New variation** to generate another version of that scene.
4. Click **Start camera**. Check your framing and the live frame rate. To switch cameras, stop capture, select the other camera, and start again.

### Choose the quality

| Quality | Best for | Processing |
| --- | --- | --- |
| Eco | Lower processing cost | Original MediaPipe mask and bilinear upscaling |
| Balanced (default) | Everyday calls | Less smoothing where motion is detected and edges guided by the camera image |
| Studio | Hair, hands and movement on a fast GPU | Robust Video Matting with temporal memory and a 720p foreground and opacity mask |

Compare the live frame rate while moving. Studio can be slow on CPUs and integrated GPUs. Changing quality or processor starts a fresh model session and keeps the camera and virtual output running.

### Camera controls

Select a camera and click **Controls** or press **C**. Fondo checks the tracking flag when you select a camera. The panel reads the other V4L2 settings. Opening the panel does not start capture or write settings.

- **Capture** lists the available input sizes with the frame rate nearest 30 fps preferred for each size. Stop capture to change it. Fondo remembers each camera's choice for this run. Preview and virtual output stay at 1280 × 720.
- **Camera face tracking** appears when a USB camera advertises the UVC automatic detection and tracking flag. The camera may detect a face without moving the image. Fondo enables **Follow me** when you select a camera with tracking already on. Toggling camera tracking also switches **Follow me** on or off.
- On a compatible **Apple Studio Display**, look for face tracking, zoom, pan and tilt. Other webcams may offer brightness, contrast, saturation and sharpness. Release a slider to apply the change or select **Reset** for the device default. Hardware changes can persist and affect other apps.
- **Follow me** on the main screen centres the upper part of your silhouette using a digital crop, even when your shoulders reach the bottom of the picture. The background stays fixed. You can change this separately for each camera during the session without writing to the device. For more room to move, reduce the camera's zoom.
- **Show mask in preview only** displays person opacity in white against black. Clean view and the virtual camera keep the normal composite.

### Use it in Google Meet

1. [Set up the V4L2 device](#set-up-the-v4l2-device) once. You can skip this if it is already installed.
2. Start the camera in Fondo and turn on **Virtual camera**. Check that the status reads **V4L2 · 1280 × 720**.
3. In Google Meet, open **Settings → Video → Camera** and choose **Fondo Virtual Camera**. Leave Fondo running. If you already opened Meet, reopen the camera menu or refresh the Meet tab before joining.

Choose your physical camera only inside Fondo. Selecting the same webcam in Meet can give a camera-unavailable error because Fondo already has it open.

If the status says **PipeWire**, Fondo could not find a dedicated V4L2 device. PipeWire-aware apps may list it as **Fondo**. For screen sharing, press **F** and share the window. **Esc** brings the controls back.

### Set up the V4L2 device

On a stock Omarchy kernel, install [v4l2loopback](https://github.com/v4l2loopback/v4l2loopback#readme) and the matching kernel headers. If you use another kernel, choose its headers instead.

```sh
omarchy pkg add linux-omarchy-headers v4l2loopback-dkms
sudo modprobe v4l2loopback exclusive_caps=1 card_label="Fondo Virtual Camera"
```

The label **Fondo Virtual Camera** must match exactly. The device number can vary. With `exclusive_caps=1`, Chromium sees the device as a camera while Fondo is writing frames to it. This is expected to change when you turn the switch off.

If the module is already loaded for another application, keep its existing configuration and add a separate device with this label. Passing new options to an already loaded module does not reconfigure it.

To load a dedicated device on boot on a system without another loopback configuration, create these two files as root. If you have an existing configuration, merge the settings with it first.

`/etc/modprobe.d/fondo.conf`

```ini
options v4l2loopback exclusive_caps=1 card_label="Fondo Virtual Camera"
```

`/etc/modules-load.d/fondo.conf`

```text
v4l2loopback
```

Run Fondo as your regular user. To check for the device, use `v4l2-ctl --list-devices` from `v4l-utils`. If the device exists but Fondo reports a permissions error, check the device ACL and make sure no other app is writing to it.

### Generate an image from a description

**From text** uses the optional Fantasi command-line app with a running image model. Try *A quiet reading room overlooking a Japanese garden, soft morning light, empty room*. The result appears under **Custom**. Fantasi keeps its PNG in `~/Pictures/Generated`.

On Omarchy, run `omarchy models status` to see which model is active. If you have an image model installed, start it with `omarchy models start <recipe>`. Check available GPU memory before switching models. The four built-in scenes work offline without Fantasi or a separate model service.

## Build and install

The current build targets **Linux x86-64**. It uses C++17, CMake, Qt 6.9 or newer, libpipewire, libyuv and libjpeg-turbo 3. GPU inference needs a working Vulkan driver for the selected device.

On Omarchy, install any missing build dependencies.

```sh
omarchy pkg add base-devel git cmake python-onnx qt6-base qt6-declarative qt6-multimedia \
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

The first build downloads both models, ONNX Runtime, ncnn, the pnnx converter and the demo portrait. CMake verifies their SHA-256 hashes. The Studio conversion uses Python with the ONNX module at build time. If the module is missing, CMake uses uv to run the converter in an isolated environment. The application embeds MediaPipe and installs the Studio model under share/fondo alongside its separate license under share/licenses/fondo. The build downloads stay in `build/`.

### Try it without a webcam

```sh
./build/fondo --demo build/astronaut.png
```

Click **Start camera**. In demo mode, the specified picture is the only input. You can compare processors, cycle through scenes and try the virtual camera without opening a physical camera.

## Shortcuts

| Key | Action |
| --- | --- |
| Space | Start or stop the camera |
| C | Open camera controls |
| 1–4 | Select a built-in scene |
| R | Generate another variation |
| T | Open the text prompt |
| M | Mirror the person in the preview and output |
| V | Toggle the virtual camera |
| F or double-click the preview | Toggle Clean view |
| Esc | Exit Clean view or close a dialog |
| ? | Show the shortcut list |
| Q | Quit |

## How it works

Fondo fits each input to a 1280 × 720 frame. Eco and Balanced run [MediaPipe Selfie Segmentation](https://github.com/google-ai-edge/mediapipe/blob/master/docs/solutions/selfie_segmentation.md) at 256 × 256 using ONNX Runtime on CPU or ncnn and Vulkan on GPU. Balanced adjusts the history weight continuously using changes in brightness and confidence, then uses a joint bilateral upsampling filter.

Studio runs [Robust Video Matting](https://github.com/PeterL1n/RobustVideoMatting) MobileNetV3 through ncnn on CPU or Vulkan. Its encoder works at 512 × 288. Four feature maps carry information between frames. The model refines both foreground colour and opacity at 1280 × 720. All modes composite on CPU.

The processor control applies to segmentation. Fantasi manages its own model separately. Fondo initially selects the highest-rated Vulkan device reported by ncnn, or the CPU when no hardware GPU is available. If GPU inference fails, Fondo reports the error and tries the CPU. A busy GPU can be slower than the CPU. Use the live frame rate to compare.

Fondo processes one frame at a time and skips new frames while busy to keep latency low. Fondo sends YUYV frames to its dedicated V4L2 loopback device. On systems without that device it publishes I420 video through PipeWire. Both outputs use 1280 × 720 at a nominal 30 fps. Actual frame delivery depends on the camera and system load.

## Privacy and limitations

- Capture and virtual output start off. Fondo processes camera frames locally in memory and does not record video or audio.
- Virtual output makes the composite available to local apps with camera access. **From text** passes your prompt to Fantasi. Camera frames stay out of that request.
- Segmentation can miss hair, fast-moving hands, or objects. Check the preview before sharing anything sensitive.
- Fondo skips incomplete MJPEG frames. If the preview stutters, try another camera, a direct USB connection, or a different processor.
- If the camera list is empty, check device permissions and close other apps using the camera. If only CPU appears, check your Vulkan driver.

## Development

`bin/test` builds the application and runs offscreen Qt tests. They cover scene generation, portrait movement across quality modes, simulated V4L2 controls, framing, mask preview, device switching, a simulated Fantasi response, shortcuts and the real QML window. The suite compares available hardware GPUs with CPU output. It never opens a physical camera.

To inspect the formats and supported controls without capturing images or writing hardware settings, use the read-only hardware check.

```sh
cmake --build build --target fondo_cameras
QT_FORCE_STDERR_LOGGING=1 QT_QPA_PLATFORM=offscreen ./build/fondo_cameras --controls
```

To explicitly test **every attached camera** locally, run the hardware check without `--controls`. It opens each camera briefly and reports processed frame counts without writing pictures or publishing a stream.

```sh
cmake --build build --target fondo_cameras
QT_QPA_PLATFORM=offscreen ./build/fondo_cameras
```

## License

Fondo source code is released under the [MIT License](LICENSE). The Studio model comes from the GPL-3.0 Robust Video Matting project. See [third-party notices](share/NOTICE) for the model, conversion and runtime licenses.
