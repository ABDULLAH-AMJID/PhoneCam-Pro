# Security Policy

## Supported Versions

| Version | Supported |
|---------|-----------|
| 3.x     | ✅ Yes     |
| 2.x     | ❌ No      |
| 1.x     | ❌ No      |

## Reporting a Vulnerability

If you find a security issue — especially anything related to the virtual camera driver, shared memory segment, or the local web server — please **do not open a public issue**.

Instead:
1. Go to the **Security** tab on this repository
2. Click **"Report a vulnerability"**
3. Describe the issue with as much detail as possible

You'll receive a response within 48 hours.

## Security Notes

- The Python server listens on `0.0.0.0:5000` by default — accessible to any device on your local network. Do not run on untrusted networks.
- The shared memory segment (`PhoneCamSharedMemory`) is accessible to any local process. This is intentional — it is how the driver reads frames from the server.
- The virtual camera driver DLL is registered in `HKEY_CLASSES_ROOT` and loaded into any process that enumerates DirectShow video capture devices.
