# Changelog

All notable changes to this fork are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); this fork continues
from upstream [taganaka/SpeedTest](https://github.com/taganaka/SpeedTest) 1.15.

## [Unreleased]

### Fixed

- `--yandex` shows the address, provider and region Yandex itself sees. They came
  from a lookup service abroad, so with split VPN routing the VPN's address was
  shown for a test that ran over the direct connection. Coordinates are left out
  of the text and JSON output in this mode, since Yandex does not give any.

## [1.18.0] - 2026-12-29

### Added

- **Netflix fast.com mode** (`--fast`), idea from
  [fast-cli](https://github.com/sindresorhus/fast-cli). Latency, download and
  upload against the Open Connect servers fast.com assigns to the client.
  fast-cli drives the web page in a headless Chromium; here the fast.com API is
  called directly, so there is no browser dependency. The API token is scraped
  from the page's app bundle, with the long-standing public token as a fallback.
  Server URLs from the API are only accepted over HTTPS on `*.nflxvideo.net`, and
  redirects are not followed. The first 2 seconds of each transfer (TCP slow
  start) are left out of the result. Idle latency is the time to first byte of a
  zero-length range request on an already open connection, so it does not
  include a handshake.
- **Latency under load / bufferbloat**, in the speedtest.net and fast.com modes.
  While download and upload run, a side connection keeps pinging the server;
  the median is reported per direction and graded A+ to F by how far it rose
  above the idle ping (Waveform bufferbloat scale). Saved to the history and
  shown by `--last`.
- **Data used** per direction (`Data` row, `DOWNLOADED_BYTES` / `UPLOADED_BYTES`,
  JSON `downloaded` / `uploaded`).
- A failed IP lookup caused by DNS now suggests checking the connection.
- `--location LAT,LON` sets the client coordinates by hand. They are used for the
  server list and for distances, for hosts where GeoIP is wrong.
- `--city NAME` asks speedtest.net to search for NAME when no server in the
  fetched list matches.

### Fixed

- The live speed read too low during the test (about 230 Mbit/s while the
  network interface moved 300): it only counted chunks that had finished and
  included the ramp-up. It now counts bytes as they arrive.
- The final result is computed the same way as the live speed: bytes moved by all
  connections over wall-clock time, without the first 2 seconds and the tail
  where connections finish one by one. Before, per-connection averages, with the
  slowest quarter of chunks dropped, were added up. Checked against the
  interface byte counter: 288.7 against 289 Mbit/s down, 295.6 against 295 up.

- Wrong location when ipapi.is misplaces the address (a server in Frankfurt was put
  in Virginia, so servers across the ocean were tested). The location is now
  cross-checked with ipwho.is, and the country reported by Cloudflare decides
  when the two disagree.
- The provider name was empty since ipapi.is changed its answer format.
- The server list is requested with the client's coordinates. speedtest.net
  picks servers from its own GeoIP of the caller, so a host whose location it got
  wrong (a VPS in one country placed in another) was given servers far away.
- `SpeedTestClient::readLine` looped forever at 100% CPU when the server closed
  the connection mid-line: `read()` returning 0 was not treated as an error.
- History lines were formatted into a fixed 256-byte buffer, so a long sponsor
  or ISP name cut the line off mid-object and the speeds after it were lost.

### Changed

- Candidate servers are probed in parallel instead of one by one.
- `--yandex --fast` and `--quality` with either mode are rejected before any
  network request instead of after the IP lookup.

## [1.17.0] - 2026-08-08

### Added

- **Line quality test** — `--quality` and `--quality-server host:port` report the
  latency spread (min / avg / max), jitter and packet loss over a burst of 60
  pings, reconnecting mid-burst so losses are counted instead of aborting the
  run. Both flags were advertised in `--help` before but were never implemented:
  `--quality` printed the usage text and exited with a failure, and
  `--quality-server` was rejected as an unrecognized option.
- **Sub-millisecond ping resolution** (`SpeedTestClient::pingMicros`). The old
  whole-millisecond rounding made every sample on a fast link read as 0–1 ms,
  which left the quality figures meaningless.
- **IPv6 support.** Sockets were hardcoded to `AF_INET`, so IPv6-only servers and
  IPv6-only clients could never connect. `host:port` parsing now also accepts
  IPv6 literals, bracketed (`[2606:9340:1002::10]:8080`) or bare.
- **Portable static binaries** via `Dockerfile.static`
  (`docker build -f Dockerfile.static -o dist .`). musl-based, no shared library
  dependencies at all, verified on Alpine, Fedora and Debian. musl is used
  deliberately: glibc's `getaddrinfo` needs NSS plugins at runtime and does not
  link statically in a reliable way.
- **Runtime CA store detection** (`CaCerts.h`). A static binary otherwise carries
  the certificate path of the distro it was built on; the trust store is now
  located at run time, so HTTPS keeps verifying certificates on any host.

### Fixed

- **Certificate verification was effectively random.** `strict_ssl_verify` was
  never initialised, so `CURLOPT_SSL_VERIFYPEER` received whatever happened to be
  on the stack — TLS verification was silently disabled whenever that byte was
  zero. It now defaults to on, and `--insecure` remains the explicit opt-out.
- **Every server appeared to be ~9000 km away.** `api.ipapi.is` moved from its
  nested response shape (`location.latitude`, `company.name`) to a flat one
  (`lat`, `lon`, `company_name`, `cc`). The parser swallowed the failure and left
  the client at latitude 0, so distances — and therefore the nearest-server
  ordering — were computed from the Gulf of Guinea. Both shapes are now accepted.
  The ISP name had gone blank for the same reason.
- Connecting to an unreachable host could block for minutes; connects now time
  out after 5 seconds (`SpeedTest_CONNECT_TIMEOUT_SEC`).
- `--test-server host` without a port silently used port 0 instead of 8080.
- Failed IP lookups now report the underlying curl error, with a hint about
  `ca-certificates` / `--insecure` when the cause is a missing trust store.

### Changed

- `-DENABLE_STATIC=ON` produces a genuinely static binary where static libraries
  exist. It previously used pkg-config's `*_STATIC_LIBRARIES` (which loses link
  order) and still pulled in the shared `libssl.so` from `find_package(OpenSSL)`,
  so `-static` could not link at all. On distros without static libraries it now
  warns and points at `Dockerfile.static`.
- Release workflow publishes static `x86_64` and `aarch64` binaries with
  checksums, and takes its release notes from this file.

## [1.16.0] - 2026-07-27

### Added

- **Interactive server picker**, the default when running in a terminal: arrow
  keys or `j`/`k` to move, `Enter` to select, `/` to filter, `s` to cycle the
  sort order (distance / ping / city / sponsor), `r` to re-ping, `a` to ping
  everything, `q` to quit. Pings are measured lazily for visible rows on eight
  worker threads and update live. `--no-select` keeps the old automatic
  lowest-ping behaviour, and that is also the fallback when there is no terminal
  (a pipe, cron, a script).
- `--list[=N]` — table of the nearest servers with a real measured ping.
- `--city NAME` — restrict candidates to servers matching a city, sponsor,
  country or host name.
- `--last` and `--history[=N]` — review previous results without re-testing.
  Every completed run is appended to
  `$XDG_STATE_HOME/speedtest++/history.jsonl` (`~/.local/state` by default).
- **Live progress display**: an npm-style spinner with the current aggregate
  throughput, replacing the row of dots. Falls back to dots when stdout is not a
  terminal and stays silent for `--output text|json`.
- **Yandex Internetometer mode** (`--yandex`) for networks where speedtest.net is
  unreachable, based on [internetometer-cli](https://github.com/Master290/internetometer-cli).
  Probe URLs from the API are accepted only over HTTPS from Yandex-owned hosts,
  and redirects are disabled. When a Russian IP is detected, the normal run
  suggests the mode.
- Shell completions for fish and zsh, installed by `make install`.
- A restyled result card, `--output json` support throughout, and `--insecure`.

### Fixed

- **Server versions were compared as floats**, so `2.11 < 2.3` and every current
  speedtest server was rejected as too old. Latency-based selection therefore
  never actually compared servers — `bestServer()` silently returned the nearest
  one. Versions are now compared component by component.
- **The server list only ever contained 10 servers.** The legacy XML endpoint
  picks those itself, and nearby cities were missing from it entirely. The list
  now comes from the JSON API (~70 servers around the client), with the XML
  endpoint kept as a fallback.
- **Segfault on an unresolvable host**: `gethostbyname_r` can report success and
  leave `result` empty, which the code then dereferenced.
- `close()` left the descriptor set, so a later `connect()` returned success on a
  dead socket.
- `--test-server` no longer reports `Ping: 0 ms` for a server it cannot reach; it
  fails with a clear message and fills in the server's details from the list.

### Changed

- `cmake_minimum_required` raised to 3.10; a fresh clone would not configure at
  all with the previous 2.7.
