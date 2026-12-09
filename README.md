# KMdigi for Windows and Linux

[🇩🇪 Deutsch](README_de.md)

**Image transmission, digital modes and beacon monitoring for the geostationary QO-100 satellite**

## Overview

On QO-100, a few tones can turn into a whole picture. With **SSTV**, you watch an image appear line by line. With **KG-STV**, it comes together in digital tiles. Use **RTTY** to type over the air, or **Waterfall Text** to make your greeting appear right in the waterfall.

All you need to get started is receiver audio. The **PSK beacon** sends text, while the **multimedia beacon** brings CW skimmer reports, DX spots and bulletins to your screen. The frequency markers in the waterfall help you tune in.

![KMdigi in KG-STV mode with a transmit image, a received test image and the waterfall](docs/screenshots/kg-stv.png)

## Operating modes at a glance

| Operating mode | Variant | Purpose |
| --- | --- | --- |
| RTTY | 45.45 baud | Standard amateur radio RTTY |
| FT4/8 | FT4, FT8 | Weak-signal operation with UTC slots and automatic QSO sequencing |
| SSTV | | Analogue image transmission |
| | Martin-1 | |
| | Martin-2 | |
| | Scottie-1 | |
| | Scottie-2 | |
| KG-STV | | Digital image transmission |
| | MSK | |
| | 4L-FSK | |
| | 8APSK 6000 bps | New high-speed mode |
| | QPSK 4410 bps | New high-speed mode |
| Waterfall Text | | Write messages in the waterfall |
| QO100 PSK Beacon | Decoder | Decodes beacon text using AO-40 FEC |
| QO100 MM Beacon | Decoder | Decodes information from the QO-100 multimedia beacon |

## Installation

Download the appropriate file from [GitHub Releases](https://github.com/dj0abr/KMdigi/releases).

- **Windows (64-bit)** – Run `setup.exe` and follow the installer.
- **Linux (x86_64, glibc 2.35 or later)** – Save `KMdigi-x86_64.AppImage` and make it executable.

  ```bash
  chmod +x KMdigi-x86_64.AppImage
  ```

## Starting KMdigi

**Windows** – Double-click **KMdigi**.

**Linux** – Double-click the AppImage.

If KMdigi does not start, open a terminal in the same folder as the AppImage and try this command.

```bash
./KMdigi-x86_64.AppImage --appimage-extract-and-run
```

**Basic setup**

To switch the interface to English, choose **Setup → Einstellungen … → Oberfläche → English**. Under **Setup → Settings … → Audio**, select your audio devices, usually USB audio devices. Then select an operating mode under **Module**. KMdigi remembers your choices.

## Satellite tracker

Enter your latitude, longitude and altitude under **Setup → Settings … → Observer location**. The **Satellite tracker** uses the saved location. Select a satellite and the minimum elevation for pass predictions. The tracker shows azimuth, elevation, range, range rate, and the times of the current and next passes. It continues tracking when you switch tabs. Orbital data from CelesTrak and AMSAT is refreshed automatically. The tracker uses the most recent usable epoch for each satellite.

Open **Select** to search by name, alias or NORAD number and narrow the results by radio use, mode and uplink, downlink or beacon band. The tracker shows the selected satellite in bold and uses it for the map. **Transponder information** below the passes lists the satellite's published frequencies and modes.

The **World map** tab shows the current position, ground track and footprint of the selected satellite. Zoom in and double-click a point on the map to set the observer's latitude and longitude. The saved altitude stays the same.

## Hardware and audio connections

### Radio with USB audio (IC-9700 example)

Connect the IC-9700 to your computer via USB. Select its USB audio device for both **Capture** and **Playback**. On the radio, set the USB audio output to **AF**. To transmit in **USB-D**, set **DATA MOD** to **USB**. You can control push-to-talk (PTT) via CAT, at the radio, or with an external control. For QO-100, you also need suitable frequency converters. [Icom manual](https://icomuk.co.uk/files/icom/PDF/productManual/IC-9700_ENG_Basic_6.pdf)

### SDR via a virtual sound card

Route the SDR's upper-sideband (USB) audio to KMdigi through a virtual audio device. On Windows, for example, select **CABLE Input** in the SDR and **CABLE Output** as the capture device in KMdigi. On Linux, capture the **monitor** of a virtual PipeWire or PulseAudio output. For receive-only operation, set **Playback** to **Disabled**. [VB-CABLE](https://vb-audio.com/Cable/)

![KMdigi audio settings with capture and playback devices](docs/screenshots/audio-einstellungen.png)

### Record receiver audio to test a decoder

1. Before the satellite pass, choose **Audio → Record WAV …** and name the file. After the pass, choose **Stop Recording**.
2. Select the module you want to test, then choose **Audio → Open WAV as RX Source …** and select the recording. The decoder and waterfall receive the audio in real time. Transmission is disabled while WAV is the active source.
3. The results stay visible when the file ends. Open the file again to repeat the test, or choose **Return to Live Reception** to switch back to your audio device.

KMdigi records **12 kHz mono 16-bit PCM WAV** files. You can play files in this format with your audio devices disabled.

### Transceiver control for FT4/FT8

The Linux AppImage includes Hamlib with `rigctld`. For other Linux builds, install Hamlib separately (`libhamlib-utils` on Debian and Ubuntu). On Windows, extract the [64-bit Hamlib package](https://github.com/Hamlib/Hamlib/releases) and select `rigctld.exe` under **Setup → Settings … → Transceiver**. On Linux, KMdigi can find `rigctld` on the executable search path.

Load the model list and select your transceiver, for example **Icom IC-9700 (3081)**. Select the detected CAT/CI-V port, such as `/dev/ttyUSB0`, `/dev/ttyACM0`, or `COM3`, and match the radio's baud rate. Use **Refresh ports** to detect newly connected devices. You can also enter a custom path or, for network radios with a compatible Hamlib driver, `address:port`. Enable transceiver control and click **OK**. KMdigi starts `rigctld` locally.

KMdigi sets the current VFO frequency and the configured CAT mode at startup and when you select a band in **FT4/8**. **USB-D / DATA-U (PKTUSB)** is the default for Icom USB-D. Choose **USB** for a radio without USB data mode. The status bar shows the frequency and mode read back from the radio. For **QO-100**, enter the actual radio dial frequency in Hz for your transverter setup.

### PTT via CAT

Enable **PTT via CAT** in the **Transceiver** tab to let KMdigi key the transmitter through `rigctld` in all transmit modes. Ordinary transmissions start after the CAT acknowledgement. For FT4/FT8, KMdigi sends the command ahead of the UTC slot and starts audio on the slot schedule. A waterfall ID and the following transmission share one keying cycle. KMdigi returns to receive after the output queue and device buffer have drained.

### Local SDR control over UDP

Bind your SDR program's UDP listener to `127.0.0.1:37028`. KMdigi sends to this fixed local address independently of the Hamlib settings.

Each datagram contains one compact UTF-8 JSON object. At startup, KMdigi sends the frequency saved for the last selected FT4/FT8 submode. Selecting a band also sends its frequency in Hz, for example `{"frequency_hz":144174000}`. For QO-100 the SDR receives the displayed downlink frequency of `10489540000` Hz.

In every transmit mode KMdigi sends `{"ptt":true}` before the transmit audio and `{"ptt":false}` after the output buffer drains. Apply each field independently. The SDR can receive the commands without sending a reply.

## Operating modes

Use the [narrowband band plan](https://amsat-dl.org/en/p4-a-nb-transponder-bandplan-and-operating-guidelines/) to choose your operating frequency.

### RTTY

Send and receive text. Tune the two tones to **2125 Hz (mark)** and **2295 Hz (space)**. To send, select **Start transmitting** and type your text.

The modem also decodes the tones relayed back by the satellite while you transmit, so you can see your own text echoed back.

### FT4/8

Select **FT4** or **FT8** in the **FT4/8** module. Click a selectable station in the receive list to call it.

In **Auto mode**, KMdigi can answer other stations' CQ calls and direct calls or repeatedly call CQ itself. Auto mode stays active after a QSO.

### SSTV

Open an image, choose the transmission format (such as Martin-1) and click **Transmit**. When receiving, tune the **sync tone to 1200 Hz** and let audio frequencies up to **2300 Hz** pass through.

Before transmitting, use **Image → Text overlay** to add callsigns and up to five custom text fields. That gives you enough room to put together a complete QSO.

### KG-STV

To send, open an image, enter your callsign and choose **MSK**, **4L-FSK**, or one of the new high-speed modes, **8APSK** or **QPSK**. The high-speed modes use robust modulation and forward error correction (FEC) for reliable image transmission.

KMdigi can automatically detect MSK and 4L-FSK on receive. Tune the signal centre to **1500 Hz**, with the outer markers at **1200 and 1800 Hz**.

With 8APSK or QPSK, tune the pilot tone just to the left of the signal into the **100 to 500 Hz** range. A steady constellation plot indicates that the receiver has locked onto the signal.

### Waterfall Text

Short greetings appear directly in the waterfall. Enter up to **24 characters** and select **Transmit**. When receiving, keep the signal within the marked range of about **525 to 2475 Hz**.

### QO-100 PSK Beacon

Find the PSK beacon at **10489.750 MHz** and tune its centre to **1500 Hz** in the USB audio. KMdigi processes the first window of audio after roughly **20 seconds**.

### QO-100 Multimedia Beacon

Find the multimedia beacon at **10489.9935 MHz**. Tune it so the **pilot tone is at 100 Hz** and the **8APSK data is centred at 1500 Hz** in the USB audio. Set the audio filter to pass roughly **60 to 2940 Hz** so the pilot tone comes through.

![Multimedia beacon monitor showing the 100 Hz pilot tone and the 1500 Hz data marker with a local test signal](docs/screenshots/mm-bake.png)

*Tuning example with a local test signal.*

## Licences

The source tree contains the licence texts for each module.

- **MIT** – [KG-STV](kgstv/LICENSE)
- **GPL-3.0-or-later** – [SSTV](sstv/LICENSE), [Waterfall Text](wftext/LICENSE), [HS modem](hsmodem/LICENSE), [multimedia beacon](mmbake/LICENSE)
- **GPL-3.0-only** – [PSK beacon](pskbake/third_party/qo100-psk/COPYING)

[Technical documentation and build instructions (German)](gui/README.md)
