// One app package asked for on its own, that packages of your indexes hold (paperboat#534): all of them come, or
// nothing does. The dialog says what it is part of and lists everything that comes; there is nothing to choose.

import {Dialog, Key, OfferAdds, type OfferRow} from '@paperboatlab/ui';
import {kindLabel} from '@paperboatlab/ui/packages';

/** `package offer <kind> <name> --json` */
export interface PartOffers {
  already_installed: boolean;
  installed_by: string[];
  offers: Offer[];
}
export interface Offer {
  package: string;
  version: string;
  index: string;
  contents: {kind: string; name: string}[];
  dependencies: Record<string, string>;
}

const rows = (o: Offer): OfferRow[] => [
  ...o.contents.map(c => [kindLabel(c.kind), c.name] as const),
  ...Object.entries(o.dependencies).map(([name, range]) => ['Package', `${name} ${range}`.trim()] as const),
];
const COUNT = ['two', 'three', 'four', 'five', 'six', 'seven', 'eight', 'nine'];

export function PartOfferDialog({
  name,
  offers,
  onInstall,
  onClose,
}: {
  name: string;
  offers: Offer[];
  onInstall: () => void;
  onClose: () => void;
}) {
  const [first] = offers;
  const n = offers.length;
  const index = offers.every(o => o.index === first.index) ? first.index : '';
  return (
    <Dialog
      type="question"
      title={n === 1 ? `Install the ${first.package} package?` : `Install ${n} packages?`}
      className="package-offer boxed"
      onClose={onClose}
      actions={
        <>
          <Key shortcut="Esc" onClick={onClose}>
            Cancel
          </Key>
          <Key kind="primary" onClick={onInstall}>
            {n === 1 ? 'Install package' : n === 2 ? 'Install both' : 'Install all'}
          </Key>
        </>
      }
    >
      {n === 1 ? (
        <>
          <p>
            {name} is part of {first.package} {first.version}, from {first.index}&apos;s index. The package brings these app packages:
          </p>
          <OfferAdds rows={rows(first)} label="What it brings" boxed />
        </>
      ) : (
        <>
          <p>
            {name} is part of {COUNT[n - 2] ?? n} packages{index && ` from ${index}'s index`}. {n === 2 ? 'Both' : 'All of them'} are
            installed, with these app packages:
          </p>
          {offers.map(o => (
            <section key={o.package}>
              <p className="offer-group">
                <b>{o.package}</b> {o.version}
                {!index && `, from ${o.index}'s index`}
              </p>
              <OfferAdds rows={rows(o)} label={o.package} boxed />
            </section>
          ))}
        </>
      )}
    </Dialog>
  );
}
