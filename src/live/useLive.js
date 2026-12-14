import { useEffect, useRef, useState } from 'react';
import mqtt from 'mqtt';
import { seal, sealLines, unseal } from './sign.js';
import { hardwareBody } from './hardware.js';

const env = import.meta.env;
const BROKER = env.VITE_MQTT_URL || 'wss://broker.hivemq.com:8884/mqtt';
const PREFIX = env.VITE_MQTT_TOPIC_PREFIX || 'jcsb/v1';
const HEARTBEAT_MS = 10000;
const STALE_MS = 25000;

const topicFor = (id) => `${PREFIX}/${id}`;

function connect() {
  return mqtt.connect(BROKER, {
    username: env.VITE_MQTT_USERNAME || undefined,
    password: env.VITE_MQTT_PASSWORD || undefined,
    clientId: `jcsb-${Math.random().toString(16).slice(2, 10)}`,
    reconnectPeriod: 3000,
    connectTimeout: 10000,
  });
}

function watchStatus(client, setStatus) {
  client.on('connect', () => setStatus('online'));
  client.on('reconnect', () => setStatus('connecting'));
  client.on('close', () => setStatus('offline'));
  client.on('error', (e) => console.warn('MQTT', e.message));
}

// Scorer side: publish the board (retained) on every change and as a heartbeat.
// `rev` numbers the change; `view` is null while the match is still loading.
export function usePublisher(keys, view, rev) {
  const [status, setStatus] = useState('connecting');
  const client = useRef(null);
  const message = useRef(null);
  const panelMessage = useRef(null);
  const id = useRef(keys.id);
  id.current = keys.id;

  const send = useRef(() => {
    if (client.current?.connected && message.current) {
      client.current.publish(topicFor(id.current), message.current, { qos: 1, retain: true });
      // Second copy for the LED cabinets.
      client.current.publish(`${topicFor(id.current)}/hw`, panelMessage.current, { qos: 1, retain: true });
    }
  });

  useEffect(() => {
    const c = connect();
    client.current = c;
    watchStatus(c, setStatus);
    c.on('connect', () => send.current());
    const beat = setInterval(() => send.current(), HEARTBEAT_MS);
    return () => {
      clearInterval(beat);
      c.end(true);
    };
  }, [keys.id]);

  useEffect(() => {
    if (!view || !rev) return;
    message.current = seal(keys.secret, { seq: rev, view });
    panelMessage.current = sealLines(keys.secret, hardwareBody(rev, view));
    send.current();
  }, [keys.secret, view, rev]);

  return status;
}

// Viewer side: accept only signed messages that are not older than the last one.
export function useSubscriber(id) {
  const [status, setStatus] = useState('connecting');
  const [view, setView] = useState(null);
  const [scorerLive, setScorerLive] = useState(false);

  useEffect(() => {
    let lastSeq = 0;
    let staleTimer;
    setView(null);
    setScorerLive(false);
    const c = connect();
    watchStatus(c, setStatus);
    c.on('connect', () => c.subscribe(topicFor(id), { qos: 1 }));
    c.on('message', (_topic, payload, packet) => {
      const data = unseal(id, payload.toString());
      if (!data?.view || data.seq < lastSeq) return;
      lastSeq = data.seq;
      setView(data.view);
      // A retained copy may be hours old, so only a fresh publish counts as live.
      if (!packet.retain) {
        setScorerLive(true);
        clearTimeout(staleTimer);
        staleTimer = setTimeout(() => setScorerLive(false), STALE_MS);
      }
    });
    return () => {
      clearTimeout(staleTimer);
      c.end(true);
    };
  }, [id]);

  return { status, view, scorerLive };
}
