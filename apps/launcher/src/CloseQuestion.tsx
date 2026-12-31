// The question over an app's window that closes with unsaved work (electron/unsaved.ts): the files by name, Save, Don't
// save and Cancel, as the apps' own "Save changes?" (paperboat#698). The names, and why a save failed, are the word of
// the app's page, which another computer may have written: they are shown as text.
import {Dialog, HelpScope, Key, WindowKeys, useTheme} from '@paperboatlab/ui';
import {FileIcon} from '@paperboatlab/ui/files';
import {useSettings, type LoadedSettings} from '@paperboatlab/ui/workspace';
import {useEffect, useState} from 'react';
import type {Question} from '../electron/unsaved.ts';
import {bridge, settingsIO} from './bridge.ts';
import {HELP} from './docs.ts';

const NAMED = 8; // names listed; the rest are counted

export function CloseQuestion({settings: loaded, keys}: {settings: LoadedSettings; keys: string | null}) {
  const [shared] = useSettings(settingsIO, loaded);
  useTheme(shared.theme);
  const [q, setQ] = useState<Question | null>(null);
  useEffect(() => {
    const stop = bridge().onCloseQuestion(setQ);
    void bridge()
      .closeQuestion()
      .then(first => setQ(now => now ?? first));
    return stop;
  }, []);
  // over the window once it has drawn
  const there = !!q;
  useEffect(() => {
    if (there) bridge().viewDrawn();
  }, [there]);
  if (!q) return null;
  const {files, running, saving, why} = q;
  const answer = bridge().answerClose;
  return (
    <>
      <HelpScope id={HELP.unsaved}>
        <Dialog
          type="question"
          title={files.length === 1 ? `Save changes to ${files[0]}?` : `Save changes to ${files.length} files?`}
          className="close-question"
          wait
          onClose={() => answer('cancel')}
          actions={
            <>
              <Key shortcut="Esc" onClick={() => answer('cancel')}>
                Cancel
              </Key>
              <Key disabled={saving} onClick={() => answer('discard')}>
                Don't save
              </Key>
              <Key kind="primary" busy={saving} onClick={() => answer('save')}>
                Save
              </Key>
            </>
          }
        >
          {files.length > 1 && (
            <ul>
              {files.slice(0, NAMED).map((name, i) => (
                <li key={i}>
                  <FileIcon name={name} className="file-icon" />
                  <bdi>{name}</bdi>
                </li>
              ))}
              {files.length > NAMED && <li className="more">and {files.length - NAMED} more</li>}
            </ul>
          )}
          <p>
            Your changes are lost if you don't save them.
            {running ? ' Closing now also stops what is running.' : ''}
          </p>
          {why && (
            <p className="field-error" role="alert">
              Not saved: <bdi>{why}</bdi>
            </p>
          )}
        </Dialog>
      </HelpScope>
      {/* the keys of the window under this view, which the view covers */}
      <span className="over-keys" style={keys === null ? undefined : {right: Number(keys)}}>
        <WindowKeys />
      </span>
    </>
  );
}
