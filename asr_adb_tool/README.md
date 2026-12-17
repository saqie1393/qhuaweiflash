# ASR ADB Tool

Standalone Windows GUI utility to enable ADB on ASR-platform MiFi/routers
(MF673-22 style web UI) that use the `api.cgi` / ubus web backend.

It performs the same five steps the device's own engineering page does:

1. **Login** to `http://<host>/` (challenge: `account/get_rand`, then
   password = standard `MD5(rand + password)`, then `account/login`).
2. **Get magic** via `version/get_magicnumber`.
3. **Generate code** — `code = MD5(magic)` using the device's custom MD5
   initial vector (see `wwmd5.c`). Pure function of the magic, fully offline.
4. **Enable ADB** via `router/router_restart_adb` with `{adbkey: code}`.
5. Use `adb devices` / `adb shell`.

## Usage

* Enter the router **IP / Host** (e.g. `ufone.blaze` or `192.168.x.1`),
  the admin user/password (default `admin` / `admin`) and the login
  **type** (`admin`).
* Click **Connect & Get Magic** — it logs in, reads the magic and fills
  in the generated code.
* Click **Enable ADB on Router**.

Offline mode: paste a 32-char **magic** into the field and the **code** is
generated instantly without logging in.

## Intended use

For enabling ADB / recovering access on devices **you own or service**.
Do not use it against devices you are not authorised to administer.

## Build

```
qmake asr_adb_tool.pro CONFIG+=release
make
```

Windows builds are produced by `.github/workflows/build-asr-tool.yml`
and published to the `ci-asr-tool` prerelease.
