// Taking a hub off the list, asked in the window (paperboat#259): the packages that only this hub brought go with it, all
// of them, so the dialog names them before the yes, and says in a line each what stays and why. There is nothing to choose.

import {Dialog, Key, OfferAdds, type OfferRow} from '@paperboatlab/ui';
import {HELP} from './docs.ts';

/** `hub remove <hub> --dry-run --json` */
export interface Removal {
  brought: {name: string; version: string; adds: string[]}[];
  stays: {name: string; why: string}[];
}

export function RemoveHubDialog({
  name,
  note,
  removal,
  onRemove,
  onClose,
}: {
  name: string;
  note?: string;
  removal: Removal;
  onRemove: () => void;
  onClose: () => void;
}) {
  const rows: OfferRow[] = removal.brought.map(p => [p.adds.join(', ') || 'Package', `${p.name} ${p.version}`.trim()]);
  return (
    <Dialog
      type="question"
      help={HELP['remove-hub']}
      title={`Take ${name} off the list?`}
      className="package-offer boxed"
      onClose={onClose}
      actions={
        <>
          <Key shortcut="Esc" autoFocus onClick={onClose}>
            Cancel
          </Key>
          <Key
            kind="danger"
            onClick={() => {
              onClose();
              onRemove();
            }}
          >
            Remove from the list
          </Key>
        </>
      }
    >
      {note && <p>{note}</p>}
      {rows.length > 0 && (
        <>
          <p>The packages that only this hub brought go too:</p>
          <OfferAdds rows={rows} label="Packages that go" boxed />
        </>
      )}
      {removal.stays.length > 0 && (
        <p>
          {removal.stays.map((s, i) => (
            <span key={s.name}>
              {i > 0 && <br />}
              {s.name} stays: {s.why}.
            </span>
          ))}
        </p>
      )}
    </Dialog>
  );
}
