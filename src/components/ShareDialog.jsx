import { useEffect, useRef, useState } from 'react';
import QRCode from 'qrcode';
import { Check, Copy, X } from 'lucide-react';

export default function ShareDialog({ link, onClose }) {
  const dialog = useRef(null);
  const input = useRef(null);
  const [qr, setQr] = useState('');
  const [copied, setCopied] = useState(false);
  const host = location.hostname;
  const reach = ['localhost', '127.0.0.1'].includes(host)
    ? 'This address only works on this computer. Share from the hosted website so others can open it.'
    : /^(10\.|192\.168\.|172\.(1[6-9]|2\d|3[01])\.)/.test(host)
      ? 'This address only works on the same Wi-Fi. Share from the hosted website for everyone else.'
      : '';

  useEffect(() => {
    dialog.current.showModal();
    QRCode.toDataURL(link, { margin: 2, width: 480 }).then(setQr);
  }, [link]);

  const copy = async () => {
    input.current.select();
    try {
      await navigator.clipboard.writeText(link);
    } catch {
      document.execCommand('copy'); // plain http has no clipboard API
    }
    setCopied(true);
  };

  return (
    <dialog ref={dialog} className="share" onClose={onClose} onClick={(e) => e.target === dialog.current && dialog.current.close()}>
      <div className="share-body">
        <div className="share-head">
          <h2>Share the live score</h2>
          <button type="button" className="icon-btn" aria-label="Close" onClick={() => dialog.current.close()}><X /></button>
        </div>
        {qr && <img src={qr} alt="QR code for the viewer link" width="240" height="240" />}
        <p>Scan the code or send the link. People can watch but cannot change the score.</p>
        {reach && <p className="warn">{reach}</p>}
        <div className="copy-row">
          <input ref={input} readOnly value={link} aria-label="Viewer link" onFocus={(e) => e.target.select()} />
          <button type="button" className="btn primary" onClick={copy}>{copied ? <Check /> : <Copy />}{copied ? 'Copied' : 'Copy'}</button>
        </div>
      </div>
    </dialog>
  );
}
