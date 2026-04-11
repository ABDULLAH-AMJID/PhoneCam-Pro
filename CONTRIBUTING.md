# Contributing to PhoneCam Pro

Thanks for wanting to contribute. Here's how.

## Setup for development

```bash
git clone https://github.com/yourusername/PhoneCam-Pro.git
cd PhoneCam-Pro
python -m venv venv
venv\Scripts\activate       # Windows
pip install -r requirements.txt
python src/server.py
```

## What can I contribute?

- **Bug fixes** — open an issue first to discuss
- **New features** — check the roadmap in README
- **Platform ports** — macOS AVFoundation driver, Linux V4L2
- **Documentation** — always welcome

## Pull request rules

- One feature or fix per PR
- Test it end-to-end before submitting
- Update README if users need to know about your change
- Clear commit messages: `fix: disconnect on iOS Safari`, `feat: QR code for phone URL`

## Reporting bugs

Use the GitHub Issue template. Always include:
- Windows version
- Python version (`python --version`)
- Phone model + browser
- Full terminal error output
