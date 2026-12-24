// Languages by the names people know. A runtime's is its manifest's `label` (runtime.toml), so a runtime added to the
// catalog needs nothing here; a station's can also be one that needs no runtime.
import {runtimeLogo} from '@paperboatlab/ui';
import type {Runtime} from '@paperboat/client/browser';

export const labelOf = (r: Runtime): string => r.label ?? r.name;

/** What a station is written in when no runtime runs it: built to a module, or Simplicial's own file. */
const NO_RUNTIME: Record<string, {mark: string; name: string}> = {
  cpp: {mark: 'c++', name: 'C++'},
  pst: {mark: 'pst', name: 'Simplicial .pst'},
};

/** A station's language: the letters of its square, and its name. */
export const stationLanguage = (language: string, runtimes: Runtime[] = []): {mark: string; name: string} => {
  const r = runtimes.find(x => x.name === language);
  return NO_RUNTIME[language] ?? {mark: runtimeLogo(language), name: r ? labelOf(r) : language};
};
