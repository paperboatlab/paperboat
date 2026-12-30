// New hub…: its name, where it is made, this computer or a server this person is a hub's host on, and the folder it
// gets there.
import {useEffect, useRef, useState} from 'react';
import {composing, Dialog, Key, Segmented} from '@paperboatlab/ui';
import type {Server} from './serverHubs.tsx';

const HERE = 'here';
const PLACEHOLDER = 'Pump Study';

export function NewHub({
  servers,
  help,
  onMake,
  onClose,
}: {
  servers: readonly Server[];
  help: string;
  /** `on`: the server it is to be made on; without one, this computer. */
  onMake: (name: string, on?: Server) => void;
  onClose: () => void;
}) {
  const [name, setName] = useState('');
  const [chosen, setChosen] = useState<string>();
  const input = useRef<HTMLInputElement>(null);
  useEffect(() => input.current?.focus(), []);
  // on a server where there is one, until another choice is made
  const place = chosen ?? servers[0]?.address ?? HERE;
  const server = servers.find(s => s.address === place);
  const typed = name.trim();
  const make = () => {
    if (!typed) return;
    onClose();
    onMake(typed, server);
  };
  return (
    <Dialog
      type="form"
      title="New hub"
      help={help}
      onClose={onClose}
      actions={
        <>
          <Key shortcut="Esc" onClick={onClose}>
            Cancel
          </Key>
          <Key kind="primary" disabled={!typed} onClick={make}>
            Make
          </Key>
        </>
      }
    >
      <div className="join-form">
        <span>Name</span>
        <span className="well">
          <input
            ref={input}
            aria-label="Name"
            value={name}
            placeholder={PLACEHOLDER}
            spellCheck={false}
            onChange={e => setName(e.target.value)}
            onKeyDown={e => {
              if (e.key !== 'Enter' || composing(e)) return;
              e.preventDefault();
              make();
            }}
          />
        </span>
        {servers.length > 0 && (
          <>
            <span>On</span>
            <span>
              <Segmented
                label="On"
                value={place}
                options={[
                  {value: HERE, label: 'This computer'},
                  // one server needs no name; several are told apart by their addresses
                  ...servers.map(s => ({value: s.address, label: servers.length === 1 ? 'Server' : s.address})),
                ]}
                onChange={setChosen}
              />
            </span>
          </>
        )}
        <span>Folder</span>
        <code className="join-address">
          {server ? '~/Hubs/' : '~/Documents/paperboat/'}
          {typed || PLACEHOLDER}
        </code>
      </div>
    </Dialog>
  );
}
