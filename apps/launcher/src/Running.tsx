// What runs on this computer, on the Stations page: each session with the stations in it, then the stations started in
// a terminal. Read again every 3 s while it shows: a window or a terminal may start or end one at any time.

import {Fragment, useCallback, useEffect, useState} from 'react';
import {AppMark, Key} from '@paperboatlab/ui';
import type {App, Client, RunningStation, Session} from '@paperboat/client/browser';
import {stopSessions, type Act} from './act.ts';
import {home, nameOf, since} from './Apps.tsx';
import {appIcon} from './Packages.tsx';

export function Running({client, act, apps}: {client: Client; act: Act; apps: App[]}) {
  const [now, setNow] = useState<{sessions: Session[]; stations: RunningStation[]} | null>(null);
  const load = useCallback(
    () =>
      Promise.all([
        client.query('session list'),
        client.query('session stations').catch(() => []), // a Paperboat before 0.21.0 lists none
      ]).then(
        ([sessions, stations]) => setNow({sessions: sessions as Session[], stations: stations as RunningStation[]}),
        () => {}, // the last list stays
      ),
    [client],
  );
  useEffect(() => {
    void load();
    const timer = setInterval(() => void load(), 3000);
    return () => clearInterval(timer);
  }, [load]);

  if (!now) return null;
  const {sessions, stations} = now;
  const byHand = stations.filter(x => !x.session);

  const station = (x: RunningStation) => (
    <tr key={x.id} aria-label={x.name}>
      <td className="in">
        <b>{x.name}</b>
        <small>{x.state === 'running' ? (x.started ? since(x.started) : '') : `${x.state}…`}</small>
      </td>
      <td className="mono folder">{home(x.folder)}</td>
      <td className="mono">ws://127.0.0.1:{x.port}</td>
      <td>
        <div className="acts">
          <Key
            size="sm"
            kind="quiet"
            round
            icon="debug-stop"
            label="Stop"
            onClick={() => void act(`session stop ${x.id}`, `Stopping ${x.name}`).then(load)}
          />
        </div>
      </td>
    </tr>
  );

  return (
    <section className="panel running" aria-label="Running">
      <div className="scroll">
        <div className="dbody">
          <div className="detail-card">
            <div className="detail-card-head">
              <b>Running</b>
            </div>
            {sessions.length + stations.length === 0 ? (
              <div className="empty-note">Nothing is running.</div>
            ) : (
              <table className="table">
                <thead>
                  <tr>
                    <th>Session</th>
                    <th>Folder</th>
                    <th>Address</th>
                    <th></th>
                  </tr>
                </thead>
                <tbody>
                  {sessions.map(s => (
                    <Fragment key={s.id}>
                      <tr aria-label={nameOf(apps, s.app)}>
                        <td>
                          <div className="owner">
                            <AppMark app={s.app} icon={appIcon(apps.find(a => a.name === s.app))} size={20} idle />
                            <span>
                              <b>{nameOf(apps, s.app)}</b>
                              <small>{s.run ? `run ${s.run} · ${since(s.started)}` : since(s.started)}</small>
                            </span>
                          </div>
                        </td>
                        <td className="mono folder">{home(s.project)}</td>
                        <td className="mono">{s.url}</td>
                        <td>
                          <div className="acts">
                            <Key
                              size="sm"
                              kind="quiet"
                              round
                              icon="debug-stop"
                              label="Stop"
                              onClick={() =>
                                void stopSessions(
                                  act,
                                  app => nameOf(apps, app),
                                  {id: s.id},
                                  `session stop ${s.id}`,
                                  `Stopping ${nameOf(apps, s.app)}`,
                                ).then(load)
                              }
                            />
                          </div>
                        </td>
                      </tr>
                      {stations.filter(x => x.session === s.id).map(station)}
                    </Fragment>
                  ))}
                  {byHand.length > 0 && (
                    <tr>
                      <td colSpan={4}>Started in a terminal</td>
                    </tr>
                  )}
                  {byHand.map(station)}
                </tbody>
              </table>
            )}
          </div>
        </div>
      </div>
    </section>
  );
}
