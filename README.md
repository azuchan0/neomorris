# morris-worm-demo

A Morris-style worm for an educational lab: it scans a /24 for open SSH
ports, brute-forces weak credentials, copies itself to each victim, and
forks a bounded set of sleeping children — a modern echo of the 1988
Morris worm's `fingerd` resource-exhaustion payload.

> ⚠️ **Educational use only.** Run it in your own isolated lab, against
> VMs you own. That's the whole point.

## How it works

1. **Scan** — forks one child per host across the target /24, probes port 22
2. **Brute-force** — tries a small user/password dictionary over SSH
3. **Infect** — on success, copies itself to `/tmp/wormdemo` via scp and
   drops a `/tmp/.wormed` marker (anti-reinfection, the fix the original
   worm lacked)
4. **Payload** — the infected copy runs with `--run` and forks up to 64
   sleeping children (bounded Morris-style resource drain)

## The lab

Four headless Debian 13 VMs under QEMU on Windows, joined by a virtual
switch (a QEMU process with `-M none` and `hubport` NICs — no host, LAN or
internet access on that segment):

| VM | IP | Role |
|---|---|---|
| debian1 | 10.10.10.11 | attacker (internet via NAT + nftables output rules) |
| debian2–4 | 10.10.10.12–14 | victims (no internet at all) |

SSH from the host on `127.0.0.1:2201–2204`. Credentials are deliberately
weak (`demo` / `demo123`) so the brute force succeeds. See `LAB.md` for the
full build-up: cloud-init seeds, network isolation, deployment and reset.

## Build & run

```bash
# on each VM
sudo apt install gcc sshpass openssh-client
gcc -Wall -O2 -o morris_demo morris_demo.c

# attack (from debian1)
./morris_demo 10.10.10
```

Watch the live log on the attacker:

```
[worm] 10.10.10.13: port 22 open, brute-forcing...
[worm] 10.10.10.13: login OK (demo / demo123)
[worm] 10.10.10.13: INFECTED -> /tmp/wormdemo
```

Inspect a victim:

```bash
cat /tmp/.wormed      # infection marker
ls -l /tmp/wormdemo   # dropped copy
pgrep -c wormdemo     # sleeping payload children
```

Cleanup:

```bash
sudo pkill -x wormdemo && rm -f /tmp/wormdemo /tmp/.wormed
```

## Mapping to the original Morris worm (1988)

| Morris | This demo |
|---|---|
| Weak/reused passwords via rsh/telnet/sendmail | Weak passwords via SSH brute force |
| Copies itself via remote shell | Copies itself via scp |
| `fingerd` loop exhausts resources | Bounded fork() sleepers (capped at 64) |
| Re-infection bugs spread it wildly | `/tmp/.wormed` marker shows the lesson |
| Sequential probing, one host at a time | fork-per-host parallel probing |

## Files

- `morris_demo.c` — the worm (single file, no dependencies)
- `LAB.md` — step-by-step lab construction and demo walkthrough
