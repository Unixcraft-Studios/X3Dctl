<img width="1408" height="538" alt="X3Dctl_logo_final_butcltleft" src="https://github.com/user-attachments/assets/4ae01d22-af40-4112-a47a-4791f61a98e1" />

[![GitHub tag (latest SemVer)](https://img.shields.io/github/v/tag/Unixcraft-Studios/X3Dctl?sort=semver)](https://github.com/Unixcraft-Studios/X3Dctl/tags)

[![RelatedRepos](https://img.shields.io/badge/related-repos-yellow)](https://relatedrepos.com/gh/Unixcraft-Studios/X3Dctl)

x3dctl is a lightweight, topology-aware command-line utility for deterministic workload placement and system posture control on AMD Ryzen processors under Linux.

It provides a deterministic interface for:

- Switching global X3D operating modes where supported.
- Applying CCD-aware process policies on supported Ryzen multi-CCD systems.
- Steering GPU IRQ affinity based on system posture and validated CPU topology.
- Inspecting L3 cache domains, CPPC preferred-core ranking, and placement decisions.

x3dctl does **not** run a daemon and performs **no background polling**. All behavior is explicit, command-driven, and runtime-only, with no ongoing background overhead.

---

## What it is

x3dctl separates **system posture** from **process policy**.

- **Mode commands** select global system posture, control the X3D driver when available, and apply GPU IRQ steering.
- **Profiles** define the built-in scheduler class, niceness, I/O priority, and affinity policy for individual applications.

This allows different workloads to run concurrently under distinct process-level policies without forcing a single global scheduling behavior.

The user-facing commands and configuration model remain the same across supported X3D and non-X3D hardware. Hardware discovery determines which placement operations are meaningful; it does not invent unsupported processor capabilities.

### Hardware topology and placement

| Detected topology | Discovery / selection | Process placement |
| --- | --- | --- |
| Asymmetric dual-domain X3D (96 MB + 32 MB L3) | L3 domain size | **Cache** CCD for gaming; **Frequency** CCD for throughput |
| Symmetric dual-domain Ryzen (equal L3) | CPPC preferred-core ranking | **Primary** (higher-ranked) CCD for gaming; **Secondary** CCD for throughput |
| Symmetric dual-domain X3D (equal 96 MB L3) | CPPC preferred-core ranking | **Primary / Secondary** if rankings distinguish the domains |
| Single L3 domain | Validated L3 domain | No additional affinity restriction |
| Unresolved domain preference | Missing, incomplete, or tied CPPC ranking | Preserve inherited process affinity |
| Invalid or inconsistent topology | Validation failure | Reject topology-dependent policy operations |

L3-sharing domains are used as the basis for discovery; they should not be assumed to map one-to-one to physical CCDs on every Ryzen generation. In particular, Zen 2 can expose multiple L3 domains per CCD. Multi-domain topologies outside the recognized single- and dual-domain placement patterns are discovered but do not receive arbitrary Primary/Secondary assignments.

The current classifier recognizes the documented 96 MB / 32 MB asymmetric X3D layout and uses validated CPPC rankings for equal-sized dual domains. Classification is conservative rather than model-name based.

---

## Documentation

For full command behavior, installation details, privilege boundaries, and troubleshooting:

```bash
man x3dctl
```

### Global mode control

| Command | Description |
| --- | --- |
| `gaming` | Select gaming posture; use X3D cache mode if available and steer GPU IRQs to the non-gaming domain when identifiable |
| `performance` | Select performance posture; use X3D frequency mode if available and set GPU IRQ affinity to X3Dctl's full CPU mask |
| `toggle` | Toggle the hardware X3D mode when its current mode can be determined |
| `status` | Report CPU model, X3D mode availability, topology, ranking, IRQ masks, and irqbalance service state |
| `run <command...>` | Launch an application using its built-in profile selected through `/etc/x3dctl.conf` |

The X3D platform driver is **optional for topology discovery and non-X3D process placement**. If its mode control is absent, X3D-specific writes are skipped; available CPU topology and CPPC data can still support process affinity and GPU IRQ steering.

Without a readable X3D hardware mode, `toggle` cannot infer a reliable global mode and will reject the request. Use `gaming` or `performance` explicitly instead.

`gaming` and `performance` are system-posture commands. They do not automatically apply a per-process profile unless an application is also supplied.

### Deterministic GPU IRQ steering

- In **gaming** posture, GPU IRQs are directed to the Frequency CCD on asymmetric X3D hardware or the Secondary CCD on ranked symmetric hardware.
- In **performance** posture, GPU IRQ affinity is set to the full online CPU mask detected by x3dctl.
- If distinct domain roles cannot be determined on non-X3D hardware, gaming posture will reject ambiguous IRQ placement unless `--no-irq` is supplied.
- `--no-irq` restores X3Dctl's full-mask baseline for posture commands; it does **not** restore the IRQ masks that existed before x3dctl ran.
- IRQ changes are runtime-only and do not persist across reboot.

The IRQ writer currently uses best-effort writes. Some kernel-managed or restricted IRQs may not accept the requested mask. Use `status` to inspect observed routing.

### Process policy application

Applications are mapped to **built-in, privilege-protected profiles** in `/etc/x3dctl.conf`. Profile definitions are compiled into the helper; the configuration file selects a profile rather than creating an arbitrary scheduling policy.

```ini
steam=gaming
blender=frequency
obs=workstation
```

If there is no matching mapping, `run` defaults to the `gaming` profile. It applies policy to the launch context and then replaces that shell with the application via `exec`. It does not change the global X3D operating mode.

### Supported profiles

| Profile | CPU affinity | Nice | Scheduler | I/O |
| --- | --- | ---: | --- | --- |
| `gaming` | Cache / Primary CCD when resolved | -5 | `SCHED_OTHER` | BE/0 |
| `unrestricted` | Inherited (no affinity write) | -1 | `SCHED_OTHER` | BE/0 |
| `frequency` | Frequency / Secondary CCD when resolved | 0 | `SCHED_OTHER` | BE/0 |
| `workstation` | Frequency / Secondary CCD when resolved | 5 | `SCHED_BATCH` | BE/4 |

- **gaming:** Foreground/cache-local placement when a preferred domain is identifiable.
- **unrestricted:** No additional CPU pinning, while retaining scheduler, nice, and I/O policy.
- **frequency:** Neutral frequency/secondary-domain policy where supported.
- **workstation:** Background or sustained-throughput-oriented policy.

**Inherited affinity** means x3dctl does not call `sched_setaffinity()` for that profile or unresolved placement. The launched process may still be restricted by its parent affinity or a cpuset/cgroup. On a valid topology with no distinct roles, the remaining scheduler, nice, and I/O policy can still be applied.

The application lookup is based on the command string provided to `run`, with basename handling in the config helper; inspect the man page for invocation and wrapper examples. Profiles cannot be defined dynamically by unprivileged callers.

---

## Status reporting

```bash
x3dctl status
```

The read-only report includes:

- CPU model and current X3D mode, or `Unavailable (No X3D driver)`.
- Validated L3 domain count, capacities, CPU counts, and affinity masks.
- CPPC ranking source, average and peak values when available.
- Hardware-dependent placement terminology: **Cache / Frequency** or **Primary / Secondary**.
- Current GPU IRQ masks, steering summary, and irqbalance service status.

On validation failure, topology and GPU IRQ audit information may be reported as unavailable rather than guessing. A missing X3D driver does not prevent the status command from running.

The previous status screenshot below illustrates the established IRQ audit. It predates the expanded 2.0.0 topology report and should be replaced once the new output is hardware-validated.

<img width="433" height="265" alt="Legacy x3dctl status report; topology-aware 2.0.0 screenshot pending" src="https://github.com/user-attachments/assets/70f7213c-61c4-4009-aa5c-6b42ba022490" />

### Note on irqbalance

The **irqbalance** service distributes hardware interrupts across available CPUs and may override manually applied affinity. On multi-CCD processors, migration can affect workload locality.

For deterministic routing, disable irqbalance or configure it not to conflict with the desired IRQ assignment. x3dctl does not depend on irqbalance; it reports its observed service state where supported. The current check uses `systemctl`, so a non-systemd host may report the service as off even when that check is unavailable.

### Note on amd_pstate / CPPC Preferred Cores

x3dctl can use CPPC preferred-core rankings to select between **equal-L3 dual domains**. The detector tries available kernel interfaces and requires a complete, consistent ranking source across the online CPUs before selecting a Primary and Secondary domain.

When the average rankings differ, the higher-average domain is Primary. Peak rank is a tie-breaker. If rankings are unavailable or inconclusive, x3dctl preserves inherited process affinity instead of choosing a CCD arbitrarily.

On **asymmetric X3D** systems with recognized cache capacities, L3 size continues to determine Cache and Frequency placement independently of CPPC ranking.

CPPC ranking reflects a relative performance preference, **not measured inter-CCD latency**. Kernel, firmware and BIOS settings can influence which ranking interfaces are exposed. For best results, use a supported AMD P-state/CPPC configuration with preferred-core support where available. x3dctl does not modify BIOS settings.

---

## Installation

### Local build and install / uninstall

```bash
make
sudo make install
sudo make uninstall
```

Local installations place the command and helper under `/usr/local/bin` and the manual under `/usr/local/share/man/man1` by default.

### Optional passwordless convenience mode

x3dctl supports optional capability-based helper execution for users who want to reduce password prompts. This is an advanced, best-effort convenience option and does not replace the normal sudo/sudoers path on every system.

Enable:

```bash
sudo make pw-install
```

Disable:

```bash
sudo make pw-uninstall
```

The extended helper capability configuration uses `CAP_SYS_NICE` and `CAP_SYS_ADMIN`; the kernel still controls which privileged operations are permitted. The helper is linked against libcap in the current build, regardless of whether extended file capabilities are enabled.

### Install from the AUR

Using an AUR helper:

```bash
yay -S x3dctl
```

Manual installation:

```bash
git clone https://aur.archlinux.org/x3dctl.git
cd x3dctl
makepkg -si
```

Remove:

```bash
sudo pacman -R x3dctl
```

The package removes installed binaries, the man page and the sudoers policy. The configuration file is preserved.

**Note:** `sudo make pw-install` is a source-install convenience target, not part of AUR/package installation.

AUR users can enable extended capability mode manually after installation:

```bash
sudo setcap 'cap_sys_nice,cap_sys_admin=ep' /usr/bin/x3dctl-helper
```

To disable it:

```bash
sudo setcap -r /usr/bin/x3dctl-helper
```

A future frontend command for managing this convenience option is under consideration; no such command is included in the current CLI.

---

## Design Goals

- Deterministic behavior and explicit user commands.
- No daemon, background polling, or PID chasing.
- Clear separation between system posture and process policy.
- Minimal privileged attack surface.
- Root-controlled configuration and immutable built-in profiles.
- Hardware-aware detection with conservative fallback behavior.
- No ongoing background overhead.
- Transparent, plain-text configuration and status reporting.

---

## Requirements

- Linux with the relevant CPU topology and affinity interfaces exposed through sysfs.
- AMD Ryzen hardware with a supported topology for distinct CCD placement; single-domain and unresolved topologies can use affinity passthrough.
- AMD X3D platform driver **only** for X3D hardware-mode writes; not required for non-X3D topology reporting or process placement.
- Appropriate privileges, normally through sudo/sudoers, for operations that require them.
- GCC and Make to build from source.
- libcap development files to build the helper, and the matching runtime library for the linked binary.

Scheduler policy classes in the current implementation use standard Linux interfaces. The project has been tested with EEVDF-based and alternative schedulers, including BMQ; scheduler-specific immutable policy backends are a future development goal, not a 2.0.0 requirement.

---

## Stability Notice

The 2.0.0 development work broadens hardware coverage while preserving the existing command model and application-to-profile configuration format.

- Existing CLI semantics and configuration formats are intended to remain stable.
- Hardware-specific placement implementation may evolve as additional AMD topologies are validated.
- Failed or ambiguous detection should not cause arbitrary CPU placement.
- Scheduler-specific, immutable policy backends are planned separately from this topology update.
- Consult `roadmap.md` and `man x3dctl` for development goals and operational details.

**Release status:** This README describes the proposed 2.0.0 implementation. The release should be tagged only after native builds and regression tests pass on supported hardware.
