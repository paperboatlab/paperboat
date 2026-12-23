// Reveal folder (Stations, the Hubs window): the key is busy from the press until the file manager has had a moment to
// come up. The call answers before its window does (cold, about half a second to one).
import {useState} from 'react';
import type {OpenFolderResult} from '../electron/bridge.ts';

const shown = 800; // ms the key stays busy at least

export function useReveal() {
  const [revealing, setRevealing] = useState(false);
  const reveal = async (open: () => Promise<OpenFolderResult>, failed: (why: string) => void) => {
    setRevealing(true);
    try {
      const [res] = await Promise.all([open(), new Promise(done => setTimeout(done, shown))]);
      if (!res.ok) failed(res.message ?? 'Unknown error');
    } finally {
      setRevealing(false);
    }
  };
  return [revealing, reveal] as const;
}
