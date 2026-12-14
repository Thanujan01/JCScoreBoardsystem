// The broker is public: anyone can publish to any topic. Each scorer has an
// Ed25519 key pair. The topic is the public key, and viewers drop every
// message that is not signed with the matching secret key.
import nacl from 'tweetnacl';

const toB64 = (bytes) =>
  btoa(String.fromCharCode(...bytes)).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');

const fromB64 = (text) =>
  Uint8Array.from(atob(text.replace(/-/g, '+').replace(/_/g, '/')), (c) => c.charCodeAt(0));

const utf8 = new TextEncoder();

export function createKeys() {
  const pair = nacl.sign.keyPair();
  return { id: toB64(pair.publicKey), secret: toB64(pair.secretKey) };
}

export const isMatchId = (id) => /^[A-Za-z0-9_-]{43}$/.test(id || '');

export function seal(secret, data) {
  const body = JSON.stringify(data);
  const sig = toB64(nacl.sign.detached(utf8.encode(body), fromB64(secret)));
  return JSON.stringify({ body, sig });
}

// For the ESP32: "signature\nbody", which needs no JSON parser there.
export const sealLines = (secret, body) =>
  `${toB64(nacl.sign.detached(utf8.encode(body), fromB64(secret)))}\n${body}`;

export function unseal(id, message) {
  try {
    const { body, sig } = JSON.parse(message);
    const ok = nacl.sign.detached.verify(utf8.encode(body), fromB64(sig), fromB64(id));
    return ok ? JSON.parse(body) : null;
  } catch {
    return null;
  }
}
