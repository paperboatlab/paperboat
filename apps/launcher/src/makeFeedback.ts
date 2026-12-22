import type {MakePackageShow} from '@paperboatlab/ui/packages';

export type MakeFeedbackId =
  | 'kit.msg.make-files-unreadable'
  | 'kit.msg.package-not-made'
  | 'kit.msg.package-made'
  | 'kit.msg.package-making'
  | 'kit.msg.package-installing'
  | 'kit.msg.package-installed'
  | 'kit.msg.package-no-addon'
  | 'kit.msg.package-not-installed'
  | 'kit.msg.package-saving'
  | 'kit.msg.package-saved'
  | 'kit.msg.package-not-saved'
  | 'kit.msg.launcher-not-opened'
  | 'kit.msg.failed';

export type MakeFeedbackFailure = {
  kind: 'make' | 'install' | 'pack';
  name: string;
  title: string;
  error: string;
};

export type MakeFeedbackPackage = {
  name: string;
  version?: string;
  place: string;
  file: string;
  count: string;
};

export type MakeFeedbackContext = {
  package?: MakeFeedbackPackage;
  failure?: MakeFeedbackFailure;
  progress?: string;
  installedCount?: number;
  packLine?: string;
};

type Item = Parameters<MakePackageShow>[0];
type Params = Record<string, string | number | null>;

const firstLine = (text: string) => text.split('\n')[0];
const named = (pkg?: MakeFeedbackPackage) => (pkg ? `${pkg.name}${pkg.version ? ` ${pkg.version}` : ''}` : '');

/** Rebuild MakePackage notices from the kit catalogue so the Launcher can pass accessible, documented messages. */
export function makeFeedback(item: Item, context: MakeFeedbackContext) {
  const pkg = context.package;
  let id: MakeFeedbackId = 'kit.msg.failed';
  let params: Params = {error: [item.title, item.detail].filter(Boolean).join(': ')};
  let failure: MakeFeedbackFailure | undefined;

  switch (item.msg) {
    case 'kit.msg.make-files-unreadable':
      id = item.msg;
      params = {error: item.detail ?? ''};
      break;
    case 'kit.msg.package-not-made':
      id = item.msg;
      failure = context.failure?.kind === 'make' ? context.failure : undefined;
      params = {name: failure?.name ?? pkg?.name ?? 'package', error: firstLine(failure?.error ?? item.detail ?? '')};
      break;
    case 'kit.msg.package-made':
      id = item.msg;
      params = {name: named(pkg), place: pkg?.place ?? '', count: pkg?.count ?? '0 app packages'};
      break;
    case 'kit.msg.package-making':
      id = item.msg;
      params = {name: pkg?.name ?? '', place: pkg?.place ?? ''};
      break;
    case 'kit.msg.package-installing':
      id = item.msg;
      params = {name: pkg?.name ?? '', place: pkg?.place ?? '', line: context.progress ?? item.detail ?? ''};
      break;
    case 'kit.msg.package-installed':
      id = item.msg;
      params = {
        name: named(pkg),
        place: pkg?.place ?? '',
        count:
          context.installedCount === undefined
            ? (pkg?.count ?? '0 app packages')
            : `${context.installedCount} app package${context.installedCount === 1 ? '' : 's'}`,
      };
      break;
    case 'kit.msg.package-no-addon':
      id = item.msg;
      params = {name: named(pkg), place: pkg?.place ?? '', package: pkg?.name ?? ''};
      break;
    case 'kit.msg.package-not-installed':
      id = item.msg;
      failure = context.failure?.kind === 'install' ? context.failure : undefined;
      params = {name: named(pkg), place: pkg?.place ?? '', error: firstLine(failure?.error ?? item.detail ?? '')};
      break;
    case 'kit.msg.package-saving':
      id = item.msg;
      params = {file: pkg?.file ?? ''};
      break;
    case 'kit.msg.package-saved':
      id = item.msg;
      params = {file: pkg?.file ?? '', line: context.packLine ?? item.detail ?? ''};
      break;
    case 'kit.msg.package-not-saved':
      id = item.msg;
      failure = context.failure?.kind === 'pack' ? context.failure : undefined;
      params = {file: pkg?.file ?? '', error: firstLine(failure?.error ?? item.detail ?? '')};
      break;
    case 'kit.msg.launcher-not-opened':
      id = item.msg;
      params = {error: item.detail ?? ''};
      break;
  }

  return {
    id,
    params,
    failure,
    metadata: {
      ...(item.id !== undefined ? {id: item.id} : {}),
      ...(item.state !== undefined ? {state: item.state} : {}),
      ...(item.actions !== undefined ? {actions: item.actions} : {}),
      ...(item.help !== undefined ? {help: item.help} : {}),
    },
  };
}
