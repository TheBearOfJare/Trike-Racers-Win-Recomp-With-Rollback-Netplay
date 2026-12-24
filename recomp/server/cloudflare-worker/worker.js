// Cloudflare Worker discovery server for Trike Racers Recomp (Method A)
// Direct UDP peer-to-peer / host-relay — NO UDP game traffic passes through this Worker.
//
// Endpoints:
//   POST   /lobbies                 -> create room (auto-fills host_ip from CF-Connecting-IP)
//   POST   /lobbies/:id/heartbeat   -> refresh room TTL & player_count / in_race
//   GET    /lobbies                 -> list non-expired open rooms
//   DELETE /lobbies/:id             -> remove room
//
// Storage:
//   Uses optional KV namespace binding `LOBBIES` if configured in wrangler.toml,
//   otherwise falls back to an isolate-local Map (handy for `wrangler dev` / quick tests).

const ROOM_TTL_MS = 35_000;
const memoryStore = new Map();

function corsHeaders() {
  return {
    "Access-Control-Allow-Origin": "*",
    "Access-Control-Allow-Methods": "GET,POST,DELETE,OPTIONS",
    "Access-Control-Allow-Headers": "Content-Type",
    "Content-Type": "application/json",
  };
}

function json(data, status = 200) {
  return new Response(JSON.stringify(data), { status, headers: corsHeaders() });
}

function sanitizeStr(v, maxLen = 31) {
  return String(v ?? "").replace(/[^\x20-\x7e]/g, "").slice(0, maxLen);
}

function makeId() {
  const bytes = new Uint8Array(6);
  crypto.getRandomValues(bytes);
  return Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("");
}

async function kvGetAll(env, now) {
  if (env && env.LOBBIES) {
    const listed = await env.LOBBIES.list({ prefix: "lobby:" });
    const out = [];
    for (const k of listed.keys) {
      const raw = await env.LOBBIES.get(k.name);
      if (!raw) continue;
      const item = JSON.parse(raw);
      if (now - item.updated_at <= ROOM_TTL_MS) out.push(item);
    }
    return out;
  }
  const out = [];
  for (const [id, item] of memoryStore.entries()) {
    if (now - item.updated_at > ROOM_TTL_MS) {
      memoryStore.delete(id);
    } else {
      out.push(item);
    }
  }
  return out;
}

async function kvPut(env, item) {
  if (env && env.LOBBIES) {
    await env.LOBBIES.put(`lobby:${item.id}`, JSON.stringify(item), { expirationTtl: 60 });
  } else {
    memoryStore.set(item.id, item);
  }
}

async function kvGet(env, id) {
  if (env && env.LOBBIES) {
    const raw = await env.LOBBIES.get(`lobby:${id}`);
    return raw ? JSON.parse(raw) : null;
  }
  return memoryStore.get(id) || null;
}

async function kvDelete(env, id) {
  if (env && env.LOBBIES) {
    await env.LOBBIES.delete(`lobby:${id}`);
  } else {
    memoryStore.delete(id);
  }
}

export default {
  async fetch(request, env) {
    if (request.method === "OPTIONS") {
      return new Response(null, { status: 204, headers: corsHeaders() });
    }

    const url = new URL(request.url);
    const parts = url.pathname.split("/").filter(Boolean);
    const now = Date.now();

    // GET /lobbies
    if (request.method === "GET" && parts.length === 1 && parts[0] === "lobbies") {
      const rooms = await kvGetAll(env, now);
      return json(rooms);
    }

    // POST /lobbies
    if (request.method === "POST" && parts.length === 1 && parts[0] === "lobbies") {
      let body = {};
      try {
        body = await request.json();
      } catch {
        return json({ error: "Invalid JSON" }, 400);
      }

      const hostIp =
        request.headers.get("CF-Connecting-IP") ||
        request.headers.get("X-Forwarded-For")?.split(",")[0]?.trim() ||
        "127.0.0.1";
      const gamePort = Math.max(1, Math.min(65535, Number(body.game_port) || 7000));
      const maxPlayers = Math.max(2, Math.min(8, Number(body.max_players) || 8));
      const playerCount = Math.max(1, Math.min(maxPlayers, Number(body.player_count) || 1));

      const id = makeId();
      const room = {
        id,
        host_ip: hostIp,
        game_port: gamePort,
        lobby_name: sanitizeStr(body.lobby_name || "Trike Lobby"),
        host_name: sanitizeStr(body.host_name || "Host"),
        track_index: Math.max(0, Math.min(10, Number(body.track_index) || 0)),
        player_count: playerCount,
        max_players: maxPlayers,
        in_race: body.in_race ? 1 : 0,
        updated_at: now,
      };
      await kvPut(env, room);
      return json({ id, host_ip: hostIp, expires_in_ms: ROOM_TTL_MS }, 201);
    }

    // POST /lobbies/:id/heartbeat
    if (request.method === "POST" && parts.length === 3 && parts[0] === "lobbies" && parts[2] === "heartbeat") {
      const id = sanitizeStr(parts[1], 32);
      const room = await kvGet(env, id);
      if (!room) return json({ error: "Not found" }, 404);

      let body = {};
      try {
        body = await request.json();
      } catch {}

      if (body.player_count !== undefined) {
        room.player_count = Math.max(1, Math.min(room.max_players, Number(body.player_count) || room.player_count));
      }
      if (body.in_race !== undefined) room.in_race = body.in_race ? 1 : 0;
      if (body.track_index !== undefined) room.track_index = Math.max(0, Math.min(10, Number(body.track_index) || 0));
      room.updated_at = now;
      await kvPut(env, room);
      return json({ ok: true, id, expires_in_ms: ROOM_TTL_MS });
    }

    // DELETE /lobbies/:id
    if (request.method === "DELETE" && parts.length === 2 && parts[0] === "lobbies") {
      const id = sanitizeStr(parts[1], 32);
      await kvDelete(env, id);
      return json({ ok: true, id });
    }

    return json({ error: "Not found" }, 404);
  },
};
