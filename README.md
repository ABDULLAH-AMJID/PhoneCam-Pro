<div align="center">

<img src="assets/icons/logo.svg" width="86" height="86" alt="PhoneCam Pro"/>

# PhoneCam Pro

**Use your phone as a real system webcam — no OBS, no DroidCam, no third-party software. 100% yours.**

[![Python](https://img.shields.io/badge/Python-3.8%2B-3776AB?style=flat-square&logo=python&logoColor=white)](https://python.org)
[![Windows](https://img.shields.io/badge/Windows-10%2F11-0078D4?style=flat-square&logo=windows&logoColor=white)](https://microsoft.com/windows)
[![License](https://img.shields.io/badge/License-MIT-4fffb0?style=flat-square)](LICENSE)
[![Stars](https://img.shields.io/github/stars/ABDULLAH-AMJID/PhoneCam-Pro?style=flat-square&color=4fffb0)](https://github.com/ABDULLAH-AMJID/PhoneCam-Pro/stargazers)

[**How It Works**](#-how-it-works) · [**Quick Start**](#-quick-start) · [**Screenshots**](#-screenshots) · [**Troubleshooting**](#-troubleshooting)

---

![PhoneCam Pro Demo](assets/screenshots/demo_banner.png)

</div>

---

## What makes this different

Every other solution (DroidCam, EpocCam, iVCam) requires you to install **their** software. This project is completely independent:

- **Custom DirectShow driver** (`PhoneCamDriver.dll`) — written from scratch in C++, registers itself as a real Windows camera device
- **Python server** — receives your phone camera over WiFi via WebSocket, writes frames into shared memory
- **The driver reads from shared memory** and delivers frames to every app on your system
- **No OBS. No third-party drivers. No subscriptions.** Just your code.

---

## ✨ Features

| Feature | Details |
|---------|---------|
| 🎥 **Real system webcam** | Custom DirectShow driver — Teams, Zoom, WhatsApp, Meet all see it as hardware |
| 📶 **Wireless (WiFi)** | Stream over local network — no cables |
| 🔌 **USB Tethering** | More stable, lower latency |
| 🔄 **Remote flip** | Switch front/back camera from PC dashboard |
| 🎚️ **Quality control** | 480p / 720p / 1080p — switchable mid-stream |
| 📊 **Live stats** | FPS, resolution, bitrate |
| 🪞 **Mirror mode** | One click |
| 📸 **Snapshot** | Save frames directly |
| 🔁 **Auto-reconnect** | Drops? Reconnects automatically |
| 📱 **Any phone** | Android (Chrome) + iPhone (Safari) |

---

## 🏗️ How It Works

```
┌──────────────┐      WiFi/USB WebSocket      ┌─────────────────────┐
│  Your Phone  │  ──── JPEG frames ────────►  │  Python Server      │
│  (Browser)   │  ◄─── Camera controls ─────  │  (src/server.py)    │
└──────────────┘                               └──────────┬──────────┘
                                                          │
                                               Writes to named
                                               shared memory
                                                          │
                                               ┌──────────▼──────────┐
                                               │  PhoneCamDriver.dll │
                                               │  (DirectShow DLL)   │
                                               │  Reads shared mem   │
                                               │  Pushes RGB frames  │
                                               └──────────┬──────────┘
                                                          │
                                      ┌───────────────────┼───────────────────┐
                                      ▼                   ▼                   ▼
                               Microsoft Teams       Zoom / Meet        WhatsApp Desktop
```

### Technical Architecture

| Component | Technology | Purpose |
|-----------|-----------|---------|
| `driver/PhoneCamDriver.cpp` | C++ / COM / DirectShow | Custom virtual camera driver |
| `src/server.py` | Python / Flask / Socket.IO | WebSocket server + shared memory writer |
| Phone page | HTML / JS / WebRTC | Camera capture + frame sending |
| PC dashboard | HTML / JS | Live preview + camera controls |
| Shared memory | Windows `CreateFileMapping` | Zero-copy frame transfer driver↔server |

---

## 📸 Screenshots

<div align="center">

| PC Dashboard | Phone Sender | In Microsoft Teams |
|:---:|:---:|:---:|
| ![PC Dashboard](assets/screenshots/pc_dashboard.png) | ![Phone UI](assets/screenshots/phone_ui.png) | ![Teams](assets/screenshots/teams_integration.png) |

</div>

---

## 🚀 Quick Start

### Requirements

- Windows 10 or 11
- Python 3.8+ ([download](https://python.org/downloads) — check ✅ "Add to PATH")
- Visual Studio Build Tools — **only needed to build the driver once** ([download free](https://visualstudio.microsoft.com/visual-cpp-build-tools/) → select "Desktop development with C++")

> **Note:** If you download a pre-built release, you don't need Visual Studio — just run `installer\install.bat`.

### Step 1 — Clone

```bash
git clone https://github.com/ABDULLAH-AMJID/PhoneCam-Pro.git
cd PhoneCam-Pro
```

### Step 2 — Install driver + dependencies

Right-click `installer\install.bat` → **Run as administrator**

This will:
- Install Python packages (`flask`, `flask-socketio`, `opencv-python`, etc.)
- Build `PhoneCamDriver.dll` using your Visual Studio compiler
- Copy the DLL to `System32`
- Register it with Windows as a DirectShow camera (`regsvr32`)

### Step 3 — Start the server

```bash
start.bat
```

Or directly:
```bash
python src/server.py
```

Output:
```
══════════════════════════════════════════════════════════════
  PhoneCam Pro — PC Server
══════════════════════════════════════════════════════════════

  PC Dashboard : http://localhost:5000
  Phone URL    : http://192.168.1.45:5000/phone   ← open on phone

  Virtual camera : PhoneCam Pro Virtual Camera ✅
══════════════════════════════════════════════════════════════
```

### Step 4 — Connect your phone

Open the **Phone URL** in your phone browser (Chrome / Safari).  
Tap **Start Streaming**.

### Step 5 — Use in Teams / Zoom / WhatsApp

**Microsoft Teams:** Settings → Devices → Camera → **PhoneCam Pro Virtual Camera**  
**Zoom:** Settings → Video → Camera → **PhoneCam Pro Virtual Camera**  
**Google Meet:** Settings → Video → **PhoneCam Pro Virtual Camera**  
**WhatsApp Desktop:** automatically uses system camera list

---

## 📁 Project Structure

```
PhoneCam-Pro/
│
├── src/
│   └── server.py                  # Python server (Flask + Socket.IO + shared memory)
│
├── driver/
│   ├── PhoneCamDriver.cpp         # DirectShow virtual camera driver (C++)
│   ├── PhoneCamDriver.def         # DLL export definitions
│   └── build_driver.bat           # Build script (Visual Studio)
│
├── installer/
│   ├── install.bat                # One-click installer (run as Admin)
│   └── uninstall.bat              # Clean uninstaller
│
├── assets/
│   ├── icons/logo.svg
│   └── screenshots/
│
├── start.bat                      # One-click launcher
├── requirements.txt
├── .gitignore
├── LICENSE
└── README.md
```

---

## 🔌 USB Tethering (recommended for best performance)

USB gives lower latency and more stable connection than WiFi.

**Android:**
1. Connect phone to PC via USB
2. Phone → Settings → Network → Hotspot & Tethering → **USB Tethering** → Enable
3. Open `http://192.168.42.129:5000/phone` on your phone browser

**iPhone:**
1. Connect via USB → trust the computer
2. Phone → Settings → Personal Hotspot → **Also Allow Via USB**
3. Open `http://172.20.10.1:5000/phone` on your phone browser

> If the IP doesn't work, run `ipconfig` on your PC and look for the USB network adapter IP.

---

## 🛠️ Troubleshooting

<details>
<summary><b>"PhoneCam Pro Virtual Camera" not showing in Teams/Zoom</b></summary>

1. Make sure `installer\install.bat` was run **as Administrator**
2. Verify registration: open Command Prompt → `regsvr32 C:\Windows\System32\PhoneCamDriver.dll`
3. Fully restart Teams/Zoom after installation
4. Check the registry: `HKEY_CLASSES_ROOT\CLSID\{A5A3A3A3-0000-0000-C000-000000000046}` should exist

</details>

<details>
<summary><b>Phone can't reach the server URL</b></summary>

1. Both devices must be on the **same WiFi network**
2. Allow Python through Windows Firewall: Windows Security → Firewall → Allow an app → add `python.exe`
3. Try `http://YOUR_PC_IP:5000/phone` — find your IP with `ipconfig`

</details>

<details>
<summary><b>Build fails — Visual Studio not found</b></summary>

1. Download [Visual Studio Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/)
2. Install → select **"Desktop development with C++"**
3. Re-run `installer\install.bat` as Administrator

Alternatively, download a pre-built `.dll` from the [Releases page](../../releases).

</details>

<details>
<summary><b>Low frame rate / lag</b></summary>

- Switch to 480p quality in the PC dashboard
- Use USB tethering instead of WiFi
- Keep phone plugged into charger
- Close other apps using camera on phone

</details>

---

## 🤝 Contributing

1. Fork the repository
2. Create a feature branch: `git checkout -b feature/your-feature`
3. Commit: `git commit -m 'feat: your feature'`
4. Push: `git push origin feature/your-feature`
5. Open a Pull Request

See [CONTRIBUTING.md](CONTRIBUTING.md) for details.

---

## 📋 Roadmap

- [ ] Pre-built DLL in Releases (no Visual Studio needed)
- [ ] Audio streaming (phone mic → PC)
- [ ] QR code for phone URL
- [ ] macOS support (AVFoundation virtual camera)
- [ ] Recording to disk
- [ ] Multiple phone support

---

## 📄 License

MIT — see [LICENSE](LICENSE).

---

<div align="center">
Made from scratch — no borrowed software, no third-party drivers. All yours.

If this helped, drop a ⭐
</div>
