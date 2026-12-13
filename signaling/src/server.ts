import { createServer } from 'node:http';
import { WebSocket, WebSocketServer } from 'ws';

interface ClientSocket extends WebSocket {
  isAlive: boolean;
  roomId?: string;
  peerId?: string;
}

interface JoinRoomMessage {
  type: 'join-room';
  roomId: string;
  peerId: string;
}

interface SignalMessage {
  type: 'signal';
  to: string;
  from: string;
  data: unknown;
}

type InboundMessage = JoinRoomMessage | SignalMessage;

const PORT = Number.parseInt(process.env.PORT ?? '8080', 10) || 8080;
const HEARTBEAT_INTERVAL_MS = 30_000;

const rooms = new Map<string, Map<string, ClientSocket>>();

function sendJson(ws: WebSocket, payload: unknown): void {
  if (ws.readyState === WebSocket.OPEN) {
    ws.send(JSON.stringify(payload));
  }
}

function leaveCurrentRoom(ws: ClientSocket): void {
  const { roomId, peerId } = ws;
  if (!roomId || !peerId) {
    return;
  }
  const room = rooms.get(roomId);
  if (!room) {
    ws.roomId = undefined;
    ws.peerId = undefined;
    return;
  }
  if (room.get(peerId) === ws) {
    room.delete(peerId);
    for (const peer of room.values()) {
      sendJson(peer, { type: 'peer-left', roomId, peerId });
    }
    if (room.size === 0) {
      rooms.delete(roomId);
    }
  }
  ws.roomId = undefined;
  ws.peerId = undefined;
}

function handleJoinRoom(ws: ClientSocket, msg: JoinRoomMessage): void {
  if (!msg.roomId || !msg.peerId) {
    return;
  }
  leaveCurrentRoom(ws);

  let room = rooms.get(msg.roomId);
  if (!room) {
    room = new Map<string, ClientSocket>();
    rooms.set(msg.roomId, room);
  }

  const existingPeers = Array.from(room.keys()).filter((id) => id !== msg.peerId);
  const previous = room.get(msg.peerId);
  if (previous && previous !== ws) {
    previous.roomId = undefined;
    previous.peerId = undefined;
    previous.terminate();
  }

  ws.roomId = msg.roomId;
  ws.peerId = msg.peerId;
  room.set(msg.peerId, ws);

  sendJson(ws, {
    type: 'room-peers',
    roomId: msg.roomId,
    peers: existingPeers,
  });

  for (const [id, peer] of room.entries()) {
    if (id !== msg.peerId) {
      sendJson(peer, {
        type: 'peer-joined',
        roomId: msg.roomId,
        peerId: msg.peerId,
      });
    }
  }
}

function handleSignal(ws: ClientSocket, msg: SignalMessage): void {
  if (!ws.roomId || !ws.peerId || !msg.to) {
    return;
  }
  const room = rooms.get(ws.roomId);
  if (!room) {
    return;
  }
  const target = room.get(msg.to);
  if (!target) {
    return;
  }
  sendJson(target, {
    type: 'signal',
    from: ws.peerId,
    data: msg.data,
  });
}

const server = createServer((req, res) => {
  if (req.url === '/health') {
    res.writeHead(200, { 'content-type': 'text/plain' });
    res.end('ok');
    return;
  }
  res.writeHead(404);
  res.end();
});

const wss = new WebSocketServer({ server });

wss.on('connection', (rawWs) => {
  const ws = rawWs as ClientSocket;
  ws.isAlive = true;

  ws.on('pong', () => {
    ws.isAlive = true;
  });

  ws.on('message', (raw) => {
    let parsed: InboundMessage;
    try {
      parsed = JSON.parse(raw.toString()) as InboundMessage;
    } catch {
      return;
    }
    if (!parsed || typeof parsed !== 'object' || !('type' in parsed)) {
      return;
    }
    if (parsed.type === 'join-room') {
      handleJoinRoom(ws, parsed);
    } else if (parsed.type === 'signal') {
      handleSignal(ws, parsed);
    }
  });

  ws.on('close', () => {
    leaveCurrentRoom(ws);
  });

  ws.on('error', () => {
    leaveCurrentRoom(ws);
  });
});

const heartbeat = setInterval(() => {
  for (const rawWs of wss.clients) {
    const ws = rawWs as ClientSocket;
    if (!ws.isAlive) {
      leaveCurrentRoom(ws);
      ws.terminate();
      continue;
    }
    ws.isAlive = false;
    ws.ping();
  }
}, HEARTBEAT_INTERVAL_MS);

wss.on('close', () => {
  clearInterval(heartbeat);
});

server.listen(PORT, () => {
  console.log(`Signaling server listening on port ${PORT}`);
});
