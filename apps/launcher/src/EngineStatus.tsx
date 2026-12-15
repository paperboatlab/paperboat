// What a container engine is doing, on the Runtimes page: starting its machine, a machine that didn't start, no machine
// yet (with the key that makes it, never made without it) and the machine being made. The state is the client's
// (`engineStatuses`, from paperboatd's events and its backends); the words are the kit's, the ones the apps' toasts say.
import {Icon, Key, Spinner, engineNews, type EngineEvent} from '@paperboatlab/ui';
import type {EngineStatus as Status} from '@paperboat/client/browser';

/** The news of one status, as the apps' toasts say it. */
export function statusNews(s: Status, make: () => void) {
  const e: EngineEvent = {event: '', ...s};
  switch (s.kind) {
    case 'starting':
      return engineNews.starting(e);
    case 'failed':
      return engineNews.startFailed(e);
    case 'missing':
      return engineNews.missing(e, make);
    case 'making':
      return engineNews.making(s.engine, s.line || undefined);
  }
}

export function EngineStatus({statuses, onMake}: {statuses: Status[]; onMake: () => void}) {
  if (!statuses.length) return null;
  return (
    <div className="engine" role="status">
      {statuses.map(s => {
        const n = statusNews(s, onMake);
        const mark =
          n.state === 'working' ? (
            <Spinner />
          ) : (
            <Icon name={n.state === 'failed' ? 'error' : 'warning'} className={n.state === 'failed' ? 'no' : ''} />
          );
        return (
          <div className={`engine-row${n.state === 'failed' ? ' bad' : ''}`} key={s.engine}>
            <span className="engine-mark">{mark}</span>
            <span className="engine-text">
              <b>{n.title}</b>
              {n.detail && <small>{n.detail}</small>}
            </span>
            {n.actions && (
              <span className="engine-acts">
                {n.actions.map(a => (
                  <Key key={a.label} size="sm" kind={a.primary ? 'primary' : undefined} onClick={a.run}>
                    {a.label}
                  </Key>
                ))}
              </span>
            )}
          </div>
        );
      })}
    </div>
  );
}
