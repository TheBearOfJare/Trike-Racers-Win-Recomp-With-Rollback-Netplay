# Trike Racers Recomp — Cloudflare Worker Lobby Directory

Lightweight **Method A** room discovery server (direct UDP host-relay, **no UDP relay fallback**). Hosts' public IPs are recorded automatically from `CF-Connecting-IP`, and rooms expire after 35 seconds without a heartbeat.

## Deploy (3 steps)
1. Install Wrangler or use `npx` (requires a free Cloudflare account):
   ```powershell
   cd recomp\server\cloudflare-worker
   npx wrangler login
   ```
2. *(Recommended for production)* Create a KV namespace so rooms are visible across all Cloudflare edge locations:
   ```powershell
   npx wrangler kv namespace create LOBBIES
   ```
   Paste the returned `id` into `wrangler.toml` under `[[kv_namespaces]]`.
3. Deploy:
   ```powershell
   npx wrangler deploy
   ```
   Wrangler prints your URL, e.g. `https://trike-racers-lobby.<your-subdomain>.workers.dev`.

## Connect the Game
Create `recomp_save\lobby.ini`:
```ini
discovery_url=https://trike-racers-lobby.<your-subdomain>.workers.dev
heartbeat_ms=15000
```
Or pass `--discovery-url https://trike-racers-lobby.<your-subdomain>.workers.dev` on launch.

- Hosts on home routers still need **UDP `7000`** forwarded on their router (no UDP relay is used).
- LAN broadcast discovery on **UDP `7001`** continues to work alongside the directory automatically.
