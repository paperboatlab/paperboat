// Asked before an app update that would leave a part of a package waiting, in the CLI's words (`app list`'s `leaves`):
// on the app's card, and where a package's page offers the update (paperboat#1254).

import {Dialog, Key} from '@paperboatlab/ui';
import type {App} from '@paperboat/client/browser';

export function UpdateQuestion({app, onClose, onUpdate}: {app: App; onClose: () => void; onUpdate: () => void}) {
  return (
    <Dialog
      type="question"
      title={`Update ${app.label}?`}
      onClose={onClose}
      actions={
        <>
          <Key shortcut="Esc" onClick={onClose}>
            Cancel
          </Key>
          <Key
            kind="primary"
            onClick={() => {
              onClose();
              onUpdate();
            }}
          >
            Update
          </Key>
        </>
      }
    >
      {app.leaves?.words.split('\n').map(line => (
        <p key={line}>{line}</p>
      ))}
    </Dialog>
  );
}
