import dgram from 'node:dgram';
import fs from 'node:fs';
import path from 'node:path';

const [portText, delayText, lossText, directory, jitterText = '0', reorderText = '0', routesText = '2'] = process.argv.slice(2);
const port = Number(portText), delay = Number(delayText), loss = Number(lossText),
  jitter = Number(jitterText), reorder = Number(reorderText), routes = Number(routesText), reorderDelay = 100;
if (!Number.isInteger(routes) || routes < 1 || routes > 4 ||
    !Number.isInteger(port) || port < 1024 || port > 65535 - routes || !Number.isFinite(delay) || delay < 0 ||
    delay > 500 || !Number.isFinite(loss) || loss < 0 || loss > 20 || !directory ||
    !Number.isInteger(jitter) || jitter < 0 || jitter > 500 || !Number.isFinite(reorder) || reorder < 0 || reorder > 20)
  throw new Error('Invalid relay arguments');
const statsPath = path.join(directory, 'relay.json');
const stopPath = path.join(directory, 'relay.stop');
const started = performance.now();
const state = { RelaySchema: 2, Ready: false, Running: true, BindAddress: '127.0.0.1', ServerPort: port,
  DelayMilliseconds: delay, LossPercent: loss, JitterMilliseconds: jitter, ReorderPercent: reorder,
  ReorderDelayMilliseconds: reorderDelay, ConditionExtensionSchema: 1, Seed: 12648430, Routes: {}, Error: null,
  BlackoutSchema: 1, Blackouts: [] };
const sockets = [];
let closing = false, pending = 0, ready = 0;
function save() {
  fs.writeFileSync(statsPath + '.tmp', JSON.stringify(state, null, 2));
  try { fs.renameSync(statsPath + '.tmp', statsPath); }
  catch (error) {
    // A Windows reader can briefly hold the destination without delete share.
    // Retry on the next stats tick; never interrupt the live UDP route for it.
    if (error.code === 'EPERM' || error.code === 'EBUSY') return false;
    throw error;
  }
  return true;
}
function finish() {
  if (closing) return;
  closing = true;
  clearInterval(timer);
  const check = setInterval(() => {
    if (pending) return;
    state.Running = false;
    if (!save()) return;
    clearInterval(check);
    for (const socket of sockets) socket.close();
  }, 10);
}
for (let role = 1; role <= routes; role++) {
  const socket = dgram.createSocket('udp4');
  sockets.push(socket);
  const clients = new Map();
  let randomState = (state.Seed + role) >>> 0;
  const random = () => {
    randomState ^= randomState << 13; randomState ^= randomState >>> 17; randomState ^= randomState << 5;
    return (randomState >>> 0) / 4294967296;
  };
  const counters = () => ({ Received: 0, Dropped: 0, Sent: 0, FirstSeconds: null, LastSeconds: 0,
    MinDelayMilliseconds: null, MaxDelayMilliseconds: 0, TotalDelayMilliseconds: 0,
    JitterMinMilliseconds: null, JitterMaxMilliseconds: 0, ReorderSelected: 0, OutOfOrder: 0,
    JitterLowCount: 0, JitterHighCount: 0, JitterLowTotalDelayMilliseconds: 0, JitterHighTotalDelayMilliseconds: 0 });
  const route = state.Routes[role] = { Port: port + role, Rebindings: 0, UpstreamPorts: [],
    ClientToServer: counters(), ServerToClient: counters(), BlackoutActive: false };
  let blackout = null;
  const updateBlackout = () => {
    const active = fs.existsSync(path.join(directory, `relay.blackout-${role}`));
    if (active === route.BlackoutActive) return;
    route.BlackoutActive = active;
    if (active) {
      blackout = { Role: role, StartedSeconds: (performance.now() - started) / 1000, EndedSeconds: null,
        ClientToServer: { Received: 0, Dropped: 0, Sent: 0 },
        ServerToClient: { Received: 0, Dropped: 0, Sent: 0 } };
      state.Blackouts.push(blackout);
    } else {
      blackout.EndedSeconds = (performance.now() - started) / 1000;
      blackout = null;
    }
    save();
  };
  route.updateBlackout = updateBlackout;
  const onError = error => { state.Error = String(error); save(); process.exitCode = 1; finish(); };
  const forward = (message, sender, destination, counter, direction, flow) => {
    updateBlackout();
    const received = performance.now();
    counter.Received++;
    counter.FirstSeconds ??= (received - started) / 1000;
    counter.LastSeconds = (received - started) / 1000;
    if (blackout) {
      counter.Dropped++;
      blackout[direction].Received++;
      blackout[direction].Dropped++;
      return;
    }
    if (random() < loss / 100) { counter.Dropped++; return; }
    const sequence = ++flow.received;
    const jitterDelay = jitter ? random() * jitter : 0;
    const selected = reorder > 0 && random() < reorder / 100;
    pending++;
    setTimeout(() => {
      updateBlackout();
      // A packet queued before the cut must not leak into the blackout.
      if (blackout) {
        pending--;
        counter.Dropped++;
        blackout[direction].Received++;
        blackout[direction].Dropped++;
        return;
      }
      const elapsed = performance.now() - received;
      if (sequence < flow.maxSent) counter.OutOfOrder++;
      flow.maxSent = Math.max(flow.maxSent, sequence);
      sender.send(message, destination, '127.0.0.1', error => {
        pending--;
        if (error) { state.Error = String(error); return; }
        counter.Sent++;
        counter.MinDelayMilliseconds = Math.min(counter.MinDelayMilliseconds ?? elapsed, elapsed);
        counter.MaxDelayMilliseconds = Math.max(counter.MaxDelayMilliseconds, elapsed);
        counter.TotalDelayMilliseconds += elapsed;
        counter.JitterMinMilliseconds = Math.min(counter.JitterMinMilliseconds ?? jitterDelay, jitterDelay);
        counter.JitterMaxMilliseconds = Math.max(counter.JitterMaxMilliseconds, jitterDelay);
        if (selected) counter.ReorderSelected++;
        if (jitter && !selected && jitterDelay <= jitter / 4) {
          counter.JitterLowCount++;
          counter.JitterLowTotalDelayMilliseconds += elapsed;
        }
        if (jitter && !selected && jitterDelay >= jitter * 3 / 4) {
          counter.JitterHighCount++;
          counter.JitterHighTotalDelayMilliseconds += elapsed;
        }
      });
    }, delay + jitterDelay + (selected ? reorderDelay : 0));
  };
  socket.on('error', onError);
  socket.on('message', (message, remote) => {
    if (closing || remote.address !== '127.0.0.1') return;
    let client = clients.get(remote.port);
    if (!client) {
      // Preserve distinct endpoint identities when a fresh game process joins.
      // Reusing one server-facing port would collide with the old net channel.
      const upstream = dgram.createSocket('udp4');
      client = { upstream, clientToServer: { received: 0, maxSent: 0 }, serverToClient: { received: 0, maxSent: 0 } };
      clients.set(remote.port, client);
      sockets.push(upstream);
      route.Rebindings++;
      const clientPort = remote.port;
      upstream.on('error', onError);
      upstream.on('message', (reply, server) => {
        if (!closing && server.address === '127.0.0.1' && server.port === port)
          forward(reply, socket, clientPort, route.ServerToClient, 'ServerToClient', client.serverToClient);
      });
      upstream.bind(0, '127.0.0.1', () => route.UpstreamPorts.push(upstream.address().port));
    }
    forward(message, client.upstream, port, route.ClientToServer, 'ClientToServer', client.clientToServer);
  });
  socket.bind(port + role, '127.0.0.1', () => {
    if (++ready === 2) { state.Ready = true; save(); fs.writeFileSync(path.join(directory, 'relay.ready'), 'ready'); }
  });
}
const timer = setInterval(() => {
  for (const route of Object.values(state.Routes)) route.updateBlackout();
  save();
  if (fs.existsSync(stopPath)) finish();
}, 100);
