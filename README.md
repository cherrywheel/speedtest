# SpeedTest++

A fast, lightweight, and modern C++ command-line speed test client supporting **speedtest.net** (raw TCP protocol), **Netflix fast.com** and **Yandex Internetometer**.

---

## Features

- **Fast & Accurate**: Uses raw TCP multi-threading to saturate bandwidth quickly.
- **Auto Server Discovery**: Selects the best server based on latency and distance.
- **Interactive Server Picker**: Choose servers interactively with filter support (`--select`).
- **Yandex Internetometer Support**: Alternative test mode (`--yandex`) when Speedtest.net is blocked or throttled.
- **Netflix fast.com Support**: Test against Netflix's Open Connect servers (`--fast`), the ones fast.com picks for your connection. Talks to the fast.com API directly, no browser needed.
- **Latency Under Load (Bufferbloat)**: Pings the server on a side connection while download and upload saturate the line, and grades how much latency rises (A+ to F).
- **Result History**: Saves test history to `~/.local/state/speedtest++/history.jsonl` viewable via `--history` or `--last`.
- **Multiple Output Formats**: Supports `verbose` (TUI/color), `text` (script-friendly), and `json` outputs.
- **Shareable Results**: Generates speedtest.net result image URLs (`--share`).

---

## Installation & Building

### Quick install

One line for Debian/Ubuntu, Fedora/RHEL/Alma/Rocky, CentOS 7, Arch, openSUSE, Alpine, Void and macOS. It installs the build dependencies, builds from source and installs to `/usr/local`. A menu offers install, update and uninstall:

```bash
curl -fsSL https://raw.githubusercontent.com/cherrywheel/speedtest/main/install.sh | sh
```

Without the menu: `... | sh -s -- install`, `update` or `uninstall`. `REF=<branch or tag>` and `PREFIX=<dir>` change what is built and where it goes.

### 1. Install System Dependencies

#### Ubuntu / Debian / Linux Mint
```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake libcurl4-openssl-dev libxml2-dev libssl-dev git
```

#### Fedora / RHEL / CentOS
```bash
sudo dnf install -y gcc-c++ cmake libcurl-devel libxml2-devel openssl-devel git
```

#### Arch Linux / Manjaro
```bash
sudo pacman -S --needed base-devel cmake curl libxml2 openssl git
```

#### OpenSUSE
```bash
sudo zypper install -y cmake gcc-c++ libcurl-devel libxml2-devel libopenssl-devel git
```

#### macOS
```bash
brew install cmake pkg-config libxml2 openssl curl git
```

---

### 2. Build from Source (Out-of-Source Build)

Always use out-of-source CMake builds to keep the source tree clean:

```bash
git clone https://github.com/cherrywheel/speedtest.git
cd speedtest

# Configure and build in 'build' directory
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build

# Install system-wide (optional)
sudo cmake --install build
```

---

### 3. Portable / Static Build (For VDS & Other Linux Machines)

If you plan to copy the compiled binary to another server/VDS with different shared library versions (to avoid `libxml2.so` missing library errors):

```bash
cmake -B build -DENABLE_STATIC=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The resulting binary in `./build/SpeedTest` will be statically linked against C++ runtimes and available static libraries, making it ready to run on target Linux machines.

---

### 4. Docker Usage

```bash
# Build Docker image
docker build -t speedtest .

# Run speed test
docker run --rm -it speedtest
```

---

## Usage Examples

```bash
# Run standard speed test (latency, download, upload)
./build/SpeedTest

# Test using Yandex Internetometer
./build/SpeedTest --yandex

# Test using Netflix fast.com
./build/SpeedTest --fast

# Interactively pick a server
./build/SpeedTest --select

# List 10 nearest servers by latency
./build/SpeedTest --list=10

# Filter servers by city/sponsor
./build/SpeedTest --city "Frankfurt"

# Pick servers near a location instead of the one GeoIP reports for this machine
./build/SpeedTest --location 35.22,-80.84 --list

# Perform download test only
./build/SpeedTest --download

# Output result in JSON format
./build/SpeedTest --output json

# View previous test history
./build/SpeedTest --last
./build/SpeedTest --history=20
```

---

## Command-Line Options

| Option | Description |
| :--- | :--- |
| `--help` | Show help message and exit |
| `--latency` | Perform latency test only |
| `--quality` | Perform quality test (includes latency) |
| `--download` | Perform download test only |
| `--upload` | Perform upload test only |
| `--share` | Generate result image URL on speedtest.net |
| `--select` | Interactively select server from list |
| `--no-select` | Automatically pick lowest-ping server |
| `--list[=N]` | List N nearest servers with ping and exit |
| `--city NAME` | Filter servers matching city/sponsor/host. If none are in the list, speedtest.net is searched for NAME |
| `--location LAT,LON` | Use these coordinates instead of the IP location, for the server list and distances |
| `--yandex` | Run test against Yandex Internetometer |
| `--fast` | Run test against Netflix fast.com |
| `--last` | Show most recent test result without running test |
| `--history[=N]` | Show last N saved test results |
| `--output TYPE` | Set output format (`verbose`, `text`, `json`) |
| `--insecure` | Disable SSL certificate verification |

---

## Latency Under Load

A connection can be fast and still feel sluggish: when the line is busy, a
router with oversized buffers queues packets for tens or hundreds of
milliseconds, and calls, games and SSH lag while a download runs. This is
bufferbloat.

While the download and upload tests run, SpeedTest++ keeps pinging the test
server on a separate connection. The result card shows the median latency
during each direction and grades how far it rose above the idle ping, on the
scale the [Waveform bufferbloat test](https://www.waveform.com/tools/bufferbloat) uses:

```
  Ping      9 ms
  ...
  Loaded    31.20 ms ↓ · 88.45 ms ↑ · bufferbloat C (+79 ms)
  Data      412.6 MB ↓ · 96.3 MB ↑
```

| Grade | Latency increase |
| :--- | :--- |
| A+ | under 5 ms |
| A | under 30 ms |
| B | under 60 ms |
| C | under 200 ms |
| D | under 400 ms |
| F | 400 ms or more |

`Data` is how much the test moved in each direction, useful on metered links.
Both are also in `--output text` (`LOADED_LATENCY_DOWNLOAD`, `BUFFERBLOAT`,
`DOWNLOADED_BYTES`, ...) and `--output json` (`loaded_latency`, `bufferbloat`,
`downloaded`, `uploaded`). The Yandex mode does not measure it yet.

---

## Troubleshooting

<details>
<summary><b>1. Error: <code>libxml2.so.16: cannot open shared object file</code></b></summary>

**Cause**: The binary was built on one Linux distribution and copied to another machine with a different `libxml2` shared library version.  
**Fix**: Build directly on the target machine, or build with static linking (`cmake -B build -DENABLE_STATIC=ON`).
</details>

<details>
<summary><b>2. Error: <code>The current CMakeCache.txt directory ... is different than ...</code></b></summary>

**Cause**: An old `CMakeCache.txt` was created directly in the project root directory.  
**Fix**: Clean out-of-source builds avoid this issue. Run `rm -rf CMakeCache.txt CMakeFiles build` and build using `cmake -B build`.
</details>

---

## Credits & References

- Reworked from https://github.com/taganaka/SpeedTest.git
- Used repos:
  - For Internetometer: https://github.com/Master290/internetometer-cli
  - Idea for fast.com mode and latency under load: https://github.com/sindresorhus/fast-cli

---

## License

SpeedTest++ is released under the [MIT License](LICENSE).

## Future Functions

Make usable binary file
