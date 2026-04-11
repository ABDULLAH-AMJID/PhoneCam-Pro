# Changelog

All notable changes to PhoneCam Pro are documented here.  
Format follows [Keep a Changelog](https://keepachangelog.com/en/1.0.0/) and [Semantic Versioning](https://semver.org/).

---

## [3.0.0] — 2025

### Added
- **Custom DirectShow virtual camera driver** (`PhoneCamDriver.dll`) — written from scratch in C++
  - Registers as a real Windows DirectShow Video Capture device
  - Zero dependency on OBS, DroidCam, EpocCam, or any third-party software
  - Uses Windows named shared memory (`CreateFileMapping`) for zero-copy frame delivery
  - Implements `IBaseFilter`, `IPin`, `IAMStreamConfig`, `IKsPropertySet`
  - Correctly reports `PIN_CATEGORY_CAPTURE` — required by Teams, Zoom, and Meet
  - Streams at 1280×720 RGB24 at 30fps by default
- **One-click installer** (`installer/install.bat`)
  - Auto-detects Visual Studio and compiles the driver
  - Copies DLL to `System32` and runs `regsvr32`
  - Installs all Python dependencies
- **One-click uninstaller** (`installer/uninstall.bat`)
- **Python server** (`src/server.py`)
  - Flask + Socket.IO WebSocket server
  - Receives JPEG frames from phone, decodes with OpenCV
  - Writes BGR frames to named shared memory for the driver
  - Registry check to verify driver installation status
- **PC Dashboard** — live preview, camera controls, stats, driver status indicator
- **Phone sender page** — camera preview, quality selector, connection mode, wake lock

### Architecture
```
Phone Browser → JPEG/WebSocket → Python Server → Shared Memory → DirectShow Driver → Teams/Zoom/etc
```

### Technical Notes
- Shared memory layout: 24-byte header (frame_ready, frame_id, width, height, stride, data_size) + raw BGR pixels
- Driver reads `frame_id` to detect new frames without locking
- `frame_ready` flag written LAST to prevent partial frame reads

---

## [2.0.0] — 2025

### Added
- WebRTC peer-to-peer streaming via PeerJS
- Bidirectional JSON data channel for remote camera control
- `RTCRtpSender.replaceTrack()` for seamless camera flip without reconnect
- Quality presets (480p/720p/1080p) with bitrate constraints via `setParameters()`
- Live FPS / resolution / bitrate stats via `getStats()` polling
- Three-layer background keep-alive: WakeLock + silent Web Audio + canvas `requestAnimationFrame`
- TURN server config for NAT traversal
- Auto-reconnect with exponential backoff
- Inline error display (no `alert()` calls)
- Human-friendly connection codes (no ambiguous chars: 0/O/1/I/L)

### Known Limitations
- Browser-only — stream visible in browser but not injectable into system camera slot
- Depended on PeerJS public server reliability

---

## [1.0.0] — 2025

### Initial Release
- Basic WebRTC stream from phone browser to PC browser
- 6-character code-based pairing
- PeerJS signaling
- Front/back camera toggle
- Connection status display
