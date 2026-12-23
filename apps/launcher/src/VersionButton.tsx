// The update channel and Paperboat's version in one split button, at the top of the Apps page: the kit's two-part
// control (the workspace well's shape). The channel part opens Settings on the channel's selector; the version part
// looks for the newest version. versionState.ts says how it looks and what it says.
import {Icon, tipsRef} from '@paperboatlab/ui';
import {versionView, type Looked} from './versionState.ts';

export function VersionButton({
  about,
  looked,
  onChannel,
  onCheck,
}: {
  about: Parameters<typeof versionView>[0]['about'];
  looked: Looked;
  onChannel: () => void;
  onCheck: () => void;
}) {
  const v = versionView({launcher: PAPERBOAT_VERSION, about, looked, now: Date.now()});
  return (
    // biome-ignore lint/a11y/useSemanticElements: two keys of one control, not a form's fieldset
    <span ref={tipsRef} className="well-pair launcher-version" role="group" aria-label="Paperboat's update channel and version">
      {about && (
        <button
          type="button"
          className="well-part launcher-channel"
          data-bar-fold="1"
          data-tip={`Update channel: ${about.channel}\nChange it in Settings`}
          aria-label={`Update channel: ${about.channel}. Change it in Settings`}
          onClick={onChannel}
        >
          {about.channel}
        </button>
      )}
      <button
        type="button"
        className={`well-part launcher-check is-${v.tone}${v.checking ? ' is-checking' : ''}${v.icon === 'warning' ? ' is-failed' : ''}`}
        data-tip={v.hint}
        aria-label={v.label}
        aria-busy={v.checking || undefined}
        onClick={v.checking ? undefined : onCheck}
      >
        <span className="bar-label">{v.text}</span>
        {v.word && <span className="launcher-check-word">{v.word}</span>}
        <Icon name={v.icon} size={14} />
      </button>
    </span>
  );
}
