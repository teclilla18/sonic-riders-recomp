# Running the Riders Rebuilt relay

The relay is one program (`riders-relay`) with no database, no files and no secrets. Any Linux server that can
receive UDP works; Oracle Cloud Always Free is the first home. Nothing here is deployed until the maintainer says so.

## Build (on any PC with Go 1.27+)

```sh
cd server/relay
GOOS=linux GOARCH=arm64 go build -trimpath -ldflags "-s -w -X main.version=$(git describe --always)" -o deploy/riders-relay .   # Ampere A1
GOOS=linux GOARCH=amd64 go build -trimpath -ldflags "-s -w -X main.version=$(git describe --always)" -o deploy/riders-relay .   # E2.1.Micro
```

The built `deploy/riders-relay` is ignored by git; never commit it.

## Install or update

1. Copy `deploy/riders-relay`, `deploy/riders-relay.service` and `deploy/install.sh` to the server
   (`scp` to a folder in your home directory).
2. On the server: `sudo bash install.sh`. It prints the health check and the counts at the end.
3. In the cloud's firewall, allow **UDP 7790** from anywhere (Oracle: Networking > Virtual cloud networks > the VCN >
   Security Lists > Default > Add Ingress Rule: source `0.0.0.0/0`, IP protocol UDP, destination port 7790).

Updating is the same three steps; the service restarts on the new binary (players in a race lose that race).

## Check it

- `systemctl status riders-relay` (running, restarts), `journalctl -u riders-relay -n 20` (counts every 10 minutes).
- `curl -s http://127.0.0.1:8090/status` (counts only), `curl -s http://127.0.0.1:8090/healthz` (`ok`).
- From a PC: start the game with `SR_RELAY=<server address>:7790` and open Online.

## Limits and health

- systemd: restart after 2 s on any exit, 256 MB memory cap, 64 tasks, no write access anywhere, throwaway user.
- The relay itself: 2,000 players, 600 rooms, 16 players per internet address, per-player packet and byte rates,
  5 wrong room codes a minute per player (flags: `-max-sessions`, `-max-rooms`, `-sessions-per-ip`).
- `-debug` logs why packets were refused (type and size only) for troubleshooting; leave it off normally.

## If the server is lost (Oracle reclaimed it, or it broke)

Make a new VM (same shape, Ubuntu), then Install above. Nothing is lost: the relay keeps no data. If the new VM
has a new address, the game needs the new address (the DNS name, once there is one, avoids this: point it at the
new VM). Players can still race on their home network or with a direct code while the server is down.

## Moving to another host

Any Linux VM with UDP works (another cloud, a home server, a Raspberry Pi 4+). Install the same way, open UDP 7790,
then point the DNS name at it. Nothing ties the relay to Oracle.

## Test builds (docs/notes/test-channel.md)

With `-files /opt/riders-test` the status port also hands out the files in `/opt/riders-test/<folder>/` (`GET /t/<folder>/<name>`), read
only. `tools/publish_test_build.py --ssh ...` puts them there; the folder must be readable by everyone (`chmod -R a+rX`), since the service
runs as a throwaway user. Nothing else is served, and without the flag the relay keeps no files at all.

## HTTPS status for the website and launcher

The status page listens on 127.0.0.1 only. To publish it over HTTPS, either put Caddy in front with a DNS name
(`reverse_proxy 127.0.0.1:8090`, automatic certificates; needs TCP 80 and 443 open), or have the relay's counts
pushed to the project's existing Cloudflare Worker. Decided with the maintainer at deployment; until then the
website shows nothing rather than a made-up number.
