import { useEffect, useRef, useState } from 'react';
import type { Ctx } from '../../ctx';
import { Switch } from '../controls';
import { DxCard, DxFact, DxFacts, DxRow, DxSelect } from './dx';

/**
 * OLSEN: on-device wake word training (olsen_wake_capture). The capture component serves its own
 * small API on port 8088 - the same one the standalone training page there uses - and answers this
 * page cross-origin only when the Origin's host is the device itself. That API has no sign-in of
 * its own (unchanged from the :8088 page); this card is only shown to a signed-in browser.
 *
 * Reached on the device's own address only: through Home Assistant ingress the :8088 port is not
 * proxied, and the card says so instead of failing silently.
 */
const SPEAKERS = ['Mike', 'Donna', 'Unspecified'];
const POLL_MS = 3000;

function base() {
  return `http://${location.hostname}:8088`;
}

async function getJson(path: string) {
  const r = await fetch(base() + path, { cache: 'no-store' });
  if (!r.ok) throw new Error(String(r.status));
  return r.json();
}

async function postCmd(path: string) {
  const r = await fetch(base() + path, { method: 'POST' });
  if (!r.ok) throw new Error(String(r.status));
  return r.json();
}

export function TrainingCard({ ctx }: { ctx: Ctx }) {
  const [st, setSt] = useState<any>(null);
  const [clips, setClips] = useState<any[]>([]);
  const [err, setErr] = useState<string | null>(null);
  const [busy, setBusy] = useState<string | null>(null);
  const [playing, setPlaying] = useState<number | null>(null);
  const audio = useRef<HTMLAudioElement | null>(null);

  const refresh = async () => {
    try {
      const [s, c] = await Promise.all([getJson('/api/status'), getJson('/api/clips')]);
      setSt(s);
      setClips(Array.isArray(c?.clips) ? c.clips : []);
      setErr(null);
    } catch {
      setErr(`Training API not reachable at ${base()}. Open this page on the device's own address (not through Home Assistant ingress).`);
    }
  };

  useEffect(() => {
    refresh();
    const t = setInterval(refresh, POLL_MS);
    return () => {
      clearInterval(t);
      audio.current?.pause();
    };
  }, []);

  const run = async (label: string, path: string) => {
    setBusy(label);
    try {
      await postCmd(path);
    } catch {
      setErr(`${label} failed`);
    } finally {
      setBusy(null);
      setTimeout(refresh, 400);
    }
  };

  const play = (id: number) => {
    audio.current?.pause();
    if (playing === id) {
      setPlaying(null);
      return;
    }
    const a = new Audio(`${base()}/api/clip?id=${id}`);
    a.onended = () => setPlaying(null);
    a.onerror = () => setPlaying(null);
    audio.current = a;
    setPlaying(id);
    a.play().catch(() => setPlaying(null));
  };

  const training = !!st?.training;
  return <>
      <DxCard title="Wake Word Training" id="card-training">
        {err && <p className="dx-err" role="alert">{err}</p>}
        <DxRow label="Training mode" hint="While on, every wake word detection, rejection and manual recording is captured from the same processed channel the wake word model hears, and sent to the trainer.">
          <Switch on={training} label="Training mode" disabled={!st || busy !== null} onChange={v => run('Training mode', `/api/training?on=${v ? 1 : 0}`)} />
        </DxRow>
        <DxRow label="Speaker">
          <DxSelect label="Speaker" value={st?.speaker ?? 'Unspecified'} options={SPEAKERS} onChange={v => run('Speaker', `/api/speaker?name=${encodeURIComponent(v)}`)} />
        </DxRow>
        <DxRow label="Record" hint="Record now captures a clip of you saying the wake word (positive). Capture background records the room without it (negative).">
          <div className="dx-launch-actions">
            <button className="dx-btn" disabled={!training || busy !== null} onClick={() => run('Record now', '/api/record')}>Record now</button>
            <button className="dx-btn" disabled={!training || busy !== null} onClick={() => run('Capture background', '/api/capture')}>Capture background</button>
            <button className="dx-btn" disabled={!st || busy !== null} onClick={() => run('Retry uploads', '/api/retry')}>Retry uploads</button>
          </div>
        </DxRow>
        {st && <DxFacts>
            <DxFact label="Status" value={st.status || '—'} />
            <DxFact label="Record mode" value={st.session_active ? (st.session_mode || 'active') : 'none (trainer idle)'} />
            <DxFact label="Clips sent" value={String(st.uploaded_total ?? 0)} />
            <DxFact label="Upload failures" value={String(st.upload_failures ?? 0)} tone={st.upload_failures ? 'warn' : undefined} />
            <DxFact label="Last upload" value={st.last_upload || '—'} />
            <DxFact label="Captured / stored" value={`${st.captured_total ?? 0} / ${st.clips_stored ?? 0}`} />
            <DxFact label="Room" value={st.room || '—'} />
            <DxFact label="Trainer" value={st.trainer_url || '—'} />
            <DxFact label="Trainer token" value={st.token_set === undefined ? '—' : st.token_set ? 'saved' : 'not set'} tone={st.token_set === false ? 'warn' : undefined} />
          </DxFacts>}
        <p className="dx-muted dx-sm"><a href={`${base()}/`} target="_blank" rel="noreferrer">Open the standalone training page (:8088)</a></p>
      </DxCard>
      <DxCard title="Recent Clips" collapsible defaultOpen={true}>
        {clips.length === 0 && <p className="dx-muted">No clips on the device.</p>}
        {clips.map(c => <DxRow key={c.id} label={`#${c.id} ${c.label} · ${c.speaker}`} hint={`${c.trigger || ''} ${c.word || ''} ${c.captured_at || ''}`.trim()}>
            <div className="dx-launch-actions">
              <span className="dx-muted dx-sm">{c.uploaded ? 'sent' : c.attempts ? `failed ×${c.attempts}` : 'pending'}</span>
              <button className="dx-btn" onClick={() => play(c.id)}>{playing === c.id ? 'Stop' : 'Play'}</button>
              <a className="dx-btn" href={`${base()}/api/clip?id=${c.id}`} download={`clip-${c.id}.wav`}>Download</a>
            </div>
          </DxRow>)}
      </DxCard>
    </>;
}
