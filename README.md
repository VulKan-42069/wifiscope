<p align="center">
  <img src="docs/figures/banner.gif" width="880" alt="Animated pixel-art banner: the WiFiScope wordmark sits between a pulsing Wi-Fi access point and a rotating radar sweep.">
</p>

<h1 align="center">WiFiScope</h1>

<p align="center">
  <strong>A low-footprint, cross-platform Wi-Fi scanner and passive 802.11 analyzer.</strong>
</p>

WiFiScope is a C++17 console application that scans Wi-Fi networks on Windows and Linux and shows
the radio, security and capability detail that the operating system usually hides. It calls the
native WLAN interfaces on each platform, decodes the 802.11 information elements in beacons and
probe responses, and renders the result in a readable terminal view, JSON or CSV. No third-party
runtime libraries are required for scanning. An optional passive monitor mode reuses the same BSS model to
reveal hidden SSIDs, observe probe requests and track client MAC addresses without injecting frames,
requesting keys or decrypting traffic.

**Jump to:** [Quick start](#quick-start) · [What it shows](#what-it-shows) · [Usage](#usage) ·
[Monitor mode](#monitor-mode) · [JSON and CSV](#json-and-csv) ·
[Windows 11 and Location access](#windows-11-and-location-access) · [Architecture](#architecture) ·
[Build from source](#build-from-source) · [Testing](#testing-and-verification) ·
[Report and evidence](#report-and-evidence) · [Known limitations](#known-limitations)

## At a glance

| Aspect | Details |
| --- | --- |
| **Platforms** | Windows 10/11 x64 and Linux |
| **Scan backends** | Native Wifi API (`wlanapi.dll`) on Windows; raw generic netlink (`nl80211`) on Linux, with no `libnl` dependency |
| **Decoding** | 25 information element types: RSN/WPA2/WPA3, PMF, WPS, HT, VHT, HE, 6 GHz operation, Country, BSS Load and more |
| **Monitor mode** | Optional and passive: Linux `nl80211` + `AF_PACKET`, Windows Npcap. Hidden-SSID reveal, probe requests, client tracking |
| **Output** | Width-aware tables, full detail view, raw IE hex dump, JSON and CSV |
| **Measured footprint** | 2.0 MB Windows executable, 6.69 MB peak working set, 0.016 s of process CPU time for a full scan |
| **Tests** | 206 automated checks, all passing |
| **Deep dive** | [23-page project report (PDF)](docs/report-masked.pdf) and [editable DOCX](docs/report-masked.docx) |

## Quick start

### Windows

The ready-to-run release is [dist/wifiscope.exe](dist/wifiscope.exe) (x64, about 2.0 MB, static CRT,
no installer, no runtime downloads). Put it in a normal local folder and open a terminal there:

```powershell
# one-shot scan
.\wifiscope.exe scan

# machine-readable output
.\wifiscope.exe --json scan > survey.json

# interactive shell with auto-scan and numbered results
.\wifiscope.exe
```

From the project folder, run `dist\wifiscope_tests.exe` to verify the core; it prints
`ALL TESTS PASSED (206/206 checks)`.

On Windows 11 24H2 the native WLAN APIs require Location access. If Windows denies the scan,
WiFiScope attempts a `netsh wlan` fallback, prints a `Results note:` when that succeeds, and
reports the error if both paths are blocked. Full detail, including raw information elements,
needs the native path. See [Windows 11 and Location access](#windows-11-and-location-access).
Windows can also associate location consent with an executable's path, so if a restricted or
sandboxed folder is denied, copy the exe to a standard local folder such as
`C:\Tools\wifiscope\` and try again.

### Linux

Linux needs a small local build (C++17 compiler, CMake 3.16+, kernel headers). Active scans and
monitor mode need root or `CAP_NET_ADMIN`:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
sudo ./build/wifiscope scan
```

A cross-built Linux executable is available as
[dist/wifiscope-linux-x86_64](dist/wifiscope-linux-x86_64). It was compiled from the same sources
with Zig, but the Linux runtime paths were not exercised on Linux hardware in this environment; a
native build is recommended. See [Build from source](#build-from-source) for prerequisites and test
commands.

## What it shows

### Scan detail

- **Windows:** `WlanScan`, `WlanGetNetworkBssList`, `WlanGetAvailableNetworkList`, connection and
  radio state, supported PHY list, profile name, OS-reported auth/cipher and driver rate set. The
  current connection is merged into the BSS list, and the connected BSS is marked in the table.
- **Linux:** `nl80211` interface dump, scan trigger with completion notification or a cached-result
  fallback, and BSS attributes including signal, frequency offset, status, age, TSF, capability and
  beacon/probe information elements.
- **Every BSS** gets identity and radio fields (BSSID, SSID, PHY, band, channel, width, center
  frequency, beacon interval, TSF, age, source), signal, capabilities, rates and full detail on
  demand. `show <n> --raw` dumps the complete raw IE blob.

### Information elements

The decoder covers 25 element types. The main families are:

- **RSN/WPA security:** group and pairwise ciphers, AKM suites, RSN capabilities, PMF capable and
  required bits, optional PMKID count/list, group management cipher, and WPA vendor elements.
- **WPS, WMM and vendor data:** WPS version, configuration state, configuration methods, device
  name, manufacturer, model, serial, UUID-E, device type and RF bands; WMM parameters.
- **Radio capabilities:** HT and VHT Capabilities/Operation, HE Capabilities/Operation, HE 6 GHz
  Band Capabilities, plus 6 GHz operation information (width, CCFS0/CCFS1 and minimum rate).
- **Regulatory and load:** Country, BSS Load, Supported Operating Classes, RM Enabled Capabilities,
  Interworking, Roaming Consortium and Extended Capabilities.
- **Basics and extras:** SSID, supported/extended rates, DS Parameter Set, TIM, ERP, Power
  Constraint, Mobility Domain and RSN Extension.

Unknown or Wi-Fi 7 EHT elements are retained with their raw bytes and shown in the element table;
they are not decoded yet.

### Security and WPS

The security summary classifies WPA/WPA2/WPA3, Personal, Enterprise, OWE, DPP and Suite-B variants,
lists cipher and AKM suites, reports PMF capable/required and shows WPS presence. The class is
derived from the RSN/WPA elements; when the OS reports something different (for example Windows
reporting WPA3-Personal for a WPA2/WPA3 transition AP), the detail view shows both for comparison.

WPS is reported only as advertised by the access point. WiFiScope does not test, brute-force or
attack WPS, and it never requests or derives WPA/WPA3 keys.

### Monitor observations

The passive engine parses radiotap and 802.11 frames. It can reveal a hidden SSID when a later
probe response or beacon carries it, record probe-request clients and their probed SSIDs, associate
client MAC addresses with BSSIDs using the ToDS/FromDS bits, and report frame counters, signal
range and a per-frequency summary. Hidden records stay hidden until evidence reveals them.

### Console, JSON and CSV

The scan table adapts to the terminal width with three column layouts; the detail view wraps fields
to fit. Output uses ANSI color and Unicode box drawing, with `--no-color`, `--color` and `--ascii`
switches for scripts and other terminals. `--json` keeps stdout machine-readable and sends status
messages to stderr. `export` writes a full JSON document or a one-row-per-BSS CSV summary.

### Screenshots

<p align="center">
  <img src="docs/figures/scan.png" width="880" alt="WiFiScope scan table showing three Wi-Fi networks with SSID, BSSID, signal, band, channel, width, PHY and security columns."><br>
  <sub>Live scan on a MediaTek Wi-Fi 6 MT7902LEN adapter; the connected BSS is marked with a dot.</sub>
</p>

<p align="center">
  <img src="docs/figures/detail.png" width="760" alt="WiFiScope detail view showing identity, radio, signal, security, RSN, PMF and WPS fields for a connected 5 GHz network."><br>
  <sub>Detail view excerpt: identity and radio, signal, and decoded security for a 5 GHz BSS.</sub>
</p>

## Usage

```
wifiscope [global options] [command [arguments]]
```

Run without arguments to start the interactive shell. It auto-scans when stdin is a terminal, so
piping a command list (`wifiscope < commands.txt`) does not trigger an unintended radio scan.

### Global options

| Option | Meaning |
| --- | --- |
| `-i, --interface <n\|name>` | Select a wireless interface (1-based index or name) |
| `--json` | Print JSON on stdout; status messages go to stderr |
| `--no-color` | Disable ANSI colors |
| `--color` | Force ANSI colors even when stdout is redirected |
| `--ascii` | Use ASCII borders instead of Unicode box drawing |
| `-h, --help` | Show help |
| `-v, --version` | Show version |

### Commands

| Command | Meaning |
| --- | --- |
| `scan` | Trigger a fresh scan and print the network table |
| `list` | Reprint the current session's results |
| `show <n> [--raw]` | Full details for network `n`; `--raw` also prints the complete IE blob in hex |
| `interfaces` | List wireless interfaces, their state, GUID and connection details |
| `interface <n\|name>` | Select the interface for later commands |
| `monitor [options]` | Passive monitor-mode capture; see [Monitor mode](#monitor-mode) |
| `watch [seconds]` | Clear the screen and rescan in a loop (default 5 s) |
| `export <file>` | Write `.json` (everything) or `.csv` (summary) |
| `clear`, `help`, `quit`, `exit` | Shell utilities |

### Examples

```powershell
# One-shot commands
wifiscope scan
wifiscope --interface 1 scan
wifiscope --json scan > survey.json
wifiscope --no-color --ascii scan
```

```text
# Interactive session
wifiscope> scan
wifiscope> interfaces
wifiscope> show 3
wifiscope> show 3 --raw
wifiscope> monitor --time 60 --band 5 --hop
wifiscope> export survey.json
wifiscope> export survey.csv
wifiscope> quit
```

Results are numbered from 1 after each scan; a new scan can change the ordering, so take the
index from the table or the JSON immediately before using `show` or `export`. The connected BSS is
marked with `●` in the table, and the active interface is marked with `>` in the interface list.

## Monitor mode

> [!IMPORTANT]
> **Passive by design.** WiFiScope never injects or replays frames, never requests, captures or
> cracks keys, and never decrypts traffic. Captures can still contain personal data; use the tool
> only in authorized environments and handle exports accordingly.

### Linux

```bash
# hop 2.4, 5 and 6 GHz channels for 60 seconds
sudo ./build/wifiscope monitor --time 60 --hop

# lock to 5 GHz channel 36 for 30 seconds
sudo ./build/wifiscope monitor --time 30 --channel 36 --band 5
```

WiFiScope saves the interface type and flags, brings it down, sets `NL80211_IFTYPE_MONITOR`,
brings it up, and restores the original type and state on every exit path. It binds an `AF_PACKET`
socket and accepts radiotap or raw 802.11 frames. Channel hopping uses `NL80211_CMD_SET_WIPHY` with
a 90 ms dwell time. Root or `CAP_NET_ADMIN` is required, and the driver must support monitor mode.

### Windows

```powershell
# Run from an Administrator terminal with Npcap installed
.\wifiscope.exe monitor --time 60
```

Windows monitor capture is optional and uses Npcap. `wpcap.dll` is loaded at runtime from the Npcap
installation; the backend requires Npcap to be installed with raw 802.11 support and an adapter
that supports monitor mode. It captures the adapter's current monitor channel. Use Npcap's
`WlanHelper.exe` to change the channel, or pass a device name with `--device` if more than one
Npcap wireless device is present. Scanning does not require Npcap or monitor mode.

### Monitor options

| Option | Meaning |
| --- | --- |
| `-t, --time <seconds>` | Capture duration; default 30, `0` means until Ctrl+C |
| `-c, --channel <n>` | Lock to one channel, for example `36` |
| `--freq <MHz>` | Lock to one frequency in MHz |
| `--hop` | Hop channels (the default when no channel or frequency is fixed) |
| `--band <2.4\|5\|6\|all>` | Bands used when hopping |
| `--device <name>` | Windows/Npcap capture device name (rarely needed) |

On Linux the hopping plan uses the 2.4 GHz, 5 GHz and 6 GHz channel sets; on Windows the current
monitor channel is captured. One radio cannot listen on every channel at once, so a hopping capture
may miss frames while it is on another channel.

## JSON and CSV

`--json scan` prints one JSON document. Status lines that would normally appear on the terminal go
to stderr, so a pipeline receives only JSON. The following excerpt is abridged; the actual output
contains all fields and every information element.

```json
{
  "tool": "wifiscope",
  "networks": [
    {
      "ssid": "HN-5G",
      "bssid": "D4:01:68:00:00:A8",
      "phy": "802.11ax",
      "width_mhz": 80,
      "security": {
        "class": "WPA2/WPA3-Personal",
        "pmf_capable": true,
        "akm_suites": [
          { "selector": "00:0F:AC:2", "name": "PSK" },
          { "selector": "00:0F:AC:8", "name": "SAE" }
        ]
      },
      "monitor": { "seen": false, "beacons": 0, "clients": [] },
      "information_elements": [
        { "id": 48, "name": "RSN", "length": 30, "hex": "0100000fac04..." }
      ]
    }
  ]
}
```

The real document adds tool/version metadata, the chosen backend and interface, the OS section,
rates, capability groups, BSS Load, Country, monitor observations per BSS and the top-level monitor
summary. A complete real example is in [docs/captures/survey.json](docs/captures/survey.json), and
the writer is [`src/core/json_export.cpp`](src/core/json_export.cpp). CSV produces one row per BSS
for spreadsheets and quick reports.

```powershell
wifiscope --json scan > survey.json
```

Inside the interactive shell, `export survey.json` and `export survey.csv` use the current session
results. The format is chosen by the file extension.

## Windows 11 and Location access

> [!IMPORTANT]
> Windows 11 24H2 gates WLAN APIs behind location consent. If the Location service is disabled, or
> desktop apps are not allowed to use location, `WlanScan` and `WlanGetNetworkBssList` return
> `ERROR_ACCESS_DENIED`. In that case WiFiScope switches to its labelled `netsh wlan` fallback.

To get full detail on Windows:

1. Open **Settings > Privacy & security > Location**. Turn on **Location services** and enable
   **Let desktop apps access your location**.
2. Keep the Windows Location service (`lfsvc`) enabled.
3. If the executable is in a restricted or sandboxed folder and Windows still denies WLAN access,
   copy `wifiscope.exe` to a normal local folder, for example `C:\Tools\wifiscope\`, and run it
   from there.
4. Check that the Wi-Fi radio is on and that the interface appears in `wifiscope interfaces`.

The fallback reads the WLAN service cache with `netsh wlan show networks mode=bssid`. It still
lists SSID, BSSID, signal, band, channel, PHY, auth/cipher, rate sets and BSS Load, but it cannot
provide raw information elements, so width and fields such as PMF, WPS, HT/VHT/HE capabilities are
missing. It also cannot force a fresh scan. WiFiScope always prints a `Results note:` line when the
fallback is active and targets English netsh output; other UI languages need the native path.

To force the fallback for a demonstration:

```powershell
$env:WIFISCOPE_FORCE_NETSH = "1"
.\wifiscope.exe scan
Remove-Item Env:WIFISCOPE_FORCE_NETSH
```

### Troubleshooting

| Symptom | What to try |
| --- | --- |
| `Scan not available: Access is denied (code 5)` | Enable Location services and desktop-app access, or keep the labelled netsh fallback. Move the exe out of restricted folders if needed. |
| Width is `-` and PMF/WPS details are missing | You are seeing netsh fallback data. Fix Location access to restore raw IE decoding. |
| `EPERM` or an access error on Linux | Run as root or grant `CAP_NET_ADMIN`. |
| `Monitor mode unavailable: Npcap is not installed` | Install Npcap with raw 802.11 support, then run the monitor command from an Administrator terminal. |
| Monitor mode finds no frames | Check that the adapter supports monitor mode and is on the expected channel; try a fixed channel instead of hopping. |
| Only `<Hidden>` is shown for an SSID | The network's beacons do not carry an SSID. A later probe response, or a passive monitor capture, may reveal it. |

## Architecture

<p align="center">
  <img src="docs/figures/architecture.png" width="880" alt="WiFiScope architecture: UI, platform-independent core, Windows and Linux providers, and a passive monitor pipeline.">
</p>

A platform-specific provider turns the OS result into one shared `BssEntry` model. The
platform-independent core decodes information elements, derives channel width and PHY, classifies
security, and renders or exports the result. The Windows and Linux monitor backends feed the same
core with radiotap or raw 802.11 frames. Tests link the core without any OS provider, which keeps
the parser and engine deterministic.

<details>
<summary><strong>Project layout</strong></summary>

```text
CMakeLists.txt                C++17 build: wifiscope_core, wifiscope, wifiscope_tests
src/main.cpp                  global option parsing
src/app.h, src/app.cpp        shell, scan flow, tables, detail view, monitor flow
src/ui.h, src/ui.cpp          ANSI styles, terminal width, paint helpers
src/core/
  model.h                     BSS, IE, security, rate, capability and monitor models
  ie_parser.*                 IE decoder, field derivation and summaries
  frames.*                    radiotap and 802.11 frame parsers
  monitor_engine.*            passive BSS/client/probe aggregation
  json_export.*               JSON document and CSV writers
  oui_table.cpp               generated OUI vendor table (40,465 entries)
  util.*                      MAC, SSID, sanitisation, channel math and strings
src/platform/
  platform.h                  provider interface
  windows_platform.cpp        Native Wifi provider + netsh fallback
  linux_netlink.*             raw generic netlink/nl80211 client
  linux_platform.cpp          Linux provider wrapper
src/monitor/
  monitor_linux.cpp           monitor mode via nl80211 + AF_PACKET
  monitor_windows.cpp         optional Npcap backend (dynamic wpcap.dll)
tests/test_core.cpp           unit tests
docs/
  report-masked.pdf/.docx      the 23-page project report (network IDs masked)
  figures/                    banner, screenshots and architecture figure
  captures/                   real terminals, JSON/CSV exports and test output
  make_banner.py              generates the animated pixel-art banner
  make_report_assets.py       generates the report figures
  build_report.py             builds the DOCX report
dist/
  wifiscope.exe               ready-to-run Windows build
  wifiscope_tests.exe         Windows test executable
  wifiscope-linux-x86_64      cross-built Linux executable (compile-verified)
```

</details>

## Build from source

| Platform | Requirements | Notes |
| --- | --- | --- |
| Windows 10/11 x64 | Visual Studio 2022 (or Build Tools) with the C++ workload; CMake 3.16+ | The CRT is linked statically (`/MT`), so the release is one executable. |
| Linux | C++17 compiler, CMake 3.16+, kernel headers (`linux-libc-dev` or equivalent), `make` | No `libnl` or libpcap dependency. Root is needed for scans and monitor mode. |

### Windows

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
.\build\Release\wifiscope_tests.exe
.\build\Release\wifiscope.exe scan
```

The output is `build\Release\wifiscope.exe` and `build\Release\wifiscope_tests.exe`. The binaries
in [dist/](dist/) were produced from this tree. The C++ compiler flags are
`/W4 /utf-8 /permissive-` with the static runtime.

### Linux

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
sudo ./build/wifiscope scan
```

The Linux build compiles with `-Wall -Wextra` and no extra link libraries. For monitor mode, run
the binary as root and make sure the adapter/driver supports `NL80211_IFTYPE_MONITOR`.

<details>
<summary><strong>Cross-compiling the Linux binary from Windows (Zig)</strong></summary>

This is what produced `dist/wifiscope-linux-x86_64`; it is a compile verification, not a substitute
for testing on Linux hardware.

```powershell
zig c++ -target x86_64-linux-musl -std=c++17 -O1 -Isrc `
  src/core/util.cpp src/core/oui_table.cpp src/core/ie_parser.cpp src/core/frames.cpp `
  src/core/monitor_engine.cpp src/core/json_export.cpp src/main.cpp src/app.cpp src/ui.cpp `
  src/platform/platform_common.cpp src/platform/linux_netlink.cpp src/platform/linux_platform.cpp `
  src/monitor/monitor_linux.cpp -o build/linux/wifiscope-linux
```

</details>

## Testing and verification

The core test executable contains **206 checks**, all passing. It covers:

- channel and frequency conversion for 2.4, 5 and 6 GHz; MAC parsing, multicast and locally
  administered detection; SSID formatting; terminal sanitisation; UTF-8 width handling;
- RSN/WPA2/WPA3 transition and PMF bits, cipher and AKM suite names, group management cipher with
  an optional zero PMKID Count, legacy-privacy and Open classification;
- a synthetic 6 GHz 802.11ax beacon with HT, HE, 6 GHz operation, RSN, WPS, Country and BSS Load
  elements, including band/channel/width/center/PHY derivation;
- malformed information elements, radiotap headers, beacon/probe-request/probe-response/data
  frames, hidden-SSID reveal, client attachment and monitor summary counters;
- Windows rate-set normalization, OUI lookup, JSON escaping and JSON type safety, and CSV output.

Run the tests with either of these commands:

```powershell
.\build\Release\wifiscope_tests.exe
```

```bash
ctest --test-dir build --output-on-failure
```

| Verification | Result |
| --- | --- |
| Windows unit tests | 206/206 checks passing |
| Live Windows native scan | Verified on Windows 11 24H2 with a MediaTek Wi-Fi 6 MT7902LEN adapter |
| Windows forced netsh fallback | Verified; basic fields only, clearly labelled |
| Linux cross-build | Full ELF executable built with Zig 0.17.1, `-Wall -Wextra`, zero warnings |
| Linux test executable | Cross-compiled with zero warnings; not run on Linux hardware here |
| Windows Npcap monitor | Not exercised here because Npcap was not installed |
| Linux scan and monitor runtime | Not exercised on Linux hardware here |

Live evidence, including the raw console transcripts, JSON/CSV exports and test output, is in
[docs/captures/](docs/captures/). The full report describes the methodology, the test groups and the
limitations in more detail.

## Report and evidence

- [Project report (PDF)](docs/report-masked.pdf) and [editable report (DOCX)](docs/report-masked.docx): 23 pages
  covering requirements, architecture, Windows and Linux implementation, information element
  decoding, monitor engine, tests, results, limits and ethics.
- [Capture directory](docs/captures/): `scan.txt`, `console-detail.txt`, `show-raw.txt`,
  `survey.json`, exported JSON/CSV, `interfaces.txt`, `help.txt`, `scan-netsh-fallback.txt`,
  `tests.txt` and `monitor-unavailable.txt`.
- [Ready-to-run binaries](dist/): Windows app, Windows tests and the cross-built Linux binary.

## Known limitations

- **EHT (Wi-Fi 7)** elements are recognized but not decoded; they are shown with raw bytes.
- **Windows monitor mode** needs Npcap with raw 802.11 support, Administrator rights, a compatible
  adapter and a fixed current channel. Use `WlanHelper.exe` to change channels.
- **Linux runtime paths** were built but not exercised on Linux hardware during this work. Monitor
  mode depends on driver support for `NL80211_IFTYPE_MONITOR` and channel changes.
- **netsh fallback** is English-only, reads the WLAN service cache, may be stale and has no raw
  information elements.
- **WPS** is only reported as advertised. There is no WPS PIN testing, handshake capture, key
  cracking or decryption.
- **Capture scope:** monitor results are aggregated into the session model; there is no PCAP file
  writer yet.
- **Vendor names** come from a generated snapshot of Wireshark's `manuf` data (40,465 prefixes);
  see [NOTICE.md](NOTICE.md).
- **Windows 11** requires Location access for the native WLAN APIs; without it only the netsh
  fallback is available.

## Ethics and privacy

WiFiScope is a passive measurement tool for coursework, lab work and authorized wireless surveys.
Do not use it to monitor networks or clients without permission. Depending on your jurisdiction,
capturing and storing MAC addresses, probe requests, SSIDs and survey location data can be
regulated. Prefer aggregated or redacted exports when sharing results, and treat JSON/CSV outputs
as sensitive.

The monitor mode is deliberately passive. It has no frame injection, no key request or recovery, no
cryptographic attack code and no traffic decryption. Hidden-SSID revelation, probe-request
observation and client tracking are standard survey capabilities; they are included for authorized
troubleshooting and education, not for unauthorized collection.

## Credits and third-party data

- **OUI vendor names** are derived from the Wireshark `manuf` data file. Wireshark is distributed
  under GPL-2.0-or-later; no Wireshark code is linked. The attribution and redistribution note are
  in [NOTICE.md](NOTICE.md).
- **Report figures and the pixel-art banner** are generated locally by scripts in `docs/`; the
  banner uses a hand-drawn bitmap font and a small fixed palette, so it has no third-party image or
  font dependency.
- **Test environment:** Windows 11 24H2 (build 26100.3476), MediaTek Wi-Fi 6 MT7902LEN adapter, and
  Zig 0.17.1 for the Linux cross-build.
