// The window that asks before a link of an invitation joins (electron/join.ts asks the server; this draws what it said,
// as text). Nothing joins without a press on Join.
import {Dialog, Icon, Key, PersonDisc, Spinner} from '@paperboatlab/ui';
import {inviteWords} from '@paperboatlab/ui/hub';
import {useEffect, useRef, useState} from 'react';
import type {Invitation} from '../electron/join.ts';
import {HELP} from './docs.ts';

/** The words of a link that lets nobody in: what it is, and what to do. */
function overSays({over, by, forHost}: Invitation): [string, string] {
  const whoever = by || 'whoever shares the hub';
  if (over === 'used')
    return [
      'This link has been used. It worked once.',
      forHost ? 'For a new one, run paperboat share on the server.' : `Ask ${whoever} for a new one.`,
    ];
  if (over === 'full') return ['This hub is full.', `Ask ${whoever} to make room, then open the link again.`];
  if (over === 'old') return ['This link no longer works.', "Press Open in Paperboat on the invitation's page again."];
  return ['This link no longer works.', 'Ask whoever sent it for a new one.'];
}

/** Where the name last joined with is kept, for the next invitation that brings none. */
const NAME = 'paperboat.invitation.name';

const ERRORS: Record<NonNullable<Invitation['error']>, string> = {
  name: "That name can't be used. Try another.",
  wait: 'Too many tries. Wait a moment, then try again.',
  away: "This hub isn't reachable right now. Try again in a moment.",
  unreached: "Can't reach the hub. Check your connection, then try again.",
  unwritten: "This hub can't keep your sign-in right now. Tell the person who shares it.",
  failed: "Couldn't join. Try again.",
};

export function JoinWindow({
  invitation,
  raised,
  onJoin,
  onRetry,
  onClose,
}: {
  invitation: Invitation;
  /** Changes as another dialog opens or closes: the question is then put on top of them again, to be seen and keyed. */
  raised: string;
  onJoin: (name: string) => void;
  onRetry: () => void;
  onClose: () => void;
}) {
  const {busy, hub, by, forHost, host, over, error, swapped} = invitation;
  const [name, setName] = useState(() => invitation.name || (localStorage.getItem(NAME) ?? ''));
  // the name the page sent comes a moment after the window: it stands in unless one was typed meanwhile
  const typed = useRef(false);
  useEffect(() => {
    if (!typed.current && invitation.name) setName(invitation.name);
  }, [invitation.name]);
  // what the server said is in: Join can be pressed
  const asks = !over && hub !== undefined;
  // a Join is on its way: there is nothing to press until it is answered
  const sending = busy && asks;
  // the field comes with the server's answer, after the window took its own first focus. A question that took another's
  // place under somebody's hands takes neither the field nor a key: they click or Tab first
  const field = useRef<HTMLInputElement>(null);
  useEffect(() => {
    if (asks && !swapped) field.current?.focus();
  }, [asks]);
  // the × is the Dialog's own, which takes no `disabled`
  const still = useRef<HTMLSpanElement>(null);
  useEffect(() => {
    const x = still.current?.closest('.dialog')?.querySelector<HTMLButtonElement>('.dialog-head .remove');
    if (x) x.disabled = sending;
  }, [sending, raised]);
  const can = asks && !busy && name.trim() !== '';
  const join = () => {
    if (!can) return;
    localStorage.setItem(NAME, name.trim());
    onJoin(name);
  };
  const [says, next] = over ? overSays(invitation) : ['', ''];

  return (
    <Dialog
      key={raised}
      help={HELP['connect-remote']}
      title={hub || 'Hub'}
      className="join-dialog"
      icon={<Icon name="hub" />}
      focus={swapped ? '.join-still' : 'input'}
      onClose={sending ? () => {} : onClose}
      actions={
        <>
          {!over && !asks && error ? (
            <Key kind="primary" busy={busy} onClick={onRetry}>
              Try again
            </Key>
          ) : (
            !over && (
              <Key kind="primary" busy={sending} disabled={!can} onClick={join}>
                Join
              </Key>
            )
          )}
          <Key shortcut="Esc" disabled={sending} onClick={onClose}>
            Cancel
          </Key>
        </>
      }
    >
      {/* where the focus rests when this question took another's place */}
      <span ref={still} className="join-still" tabIndex={-1} />
      {over ? (
        <div role="status">
          <p className="join-says">{says}</p>
          <p className="join-says">{next}</p>
        </div>
      ) : (
        <>
          {asks && (
            <p className="join-by">
              {forHost ? (
                'You become the host of this hub.'
              ) : (
                <>
                  <PersonDisc name={by ?? ''} color={1} small /> {by} invites you to this hub.
                </>
              )}
            </p>
          )}
          <div className="join-form">
            {/* the hub's name and the inviter's are only what that server says: its address is what was linked */}
            <span>Address</span>
            <span className="join-address">{host}</span>
            {asks && (
              <>
                <label htmlFor="join-name">Your name</label>
                <span className="well">
                  <input
                    ref={field}
                    id="join-name"
                    maxLength={30}
                    value={name}
                    onChange={e => {
                      typed.current = true;
                      setName(e.target.value);
                    }}
                    // a key held down in the window before this one joins nothing
                    onKeyDown={e => e.key === 'Enter' && !e.repeat && join()}
                  />
                </span>
              </>
            )}
          </div>
          {asks && invitation.plain && <p className="join-says">{inviteWords().unencrypted}</p>}
          {busy && !asks && (
            <p className="join-says">
              <Spinner /> reading the invitation
            </p>
          )}
          {error && (
            <p className="field-error" role="alert">
              {ERRORS[error]}
            </p>
          )}
        </>
      )}
    </Dialog>
  );
}
