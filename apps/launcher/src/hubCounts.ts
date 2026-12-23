// A hub's counts are said once: the strip's are those File types counts (`hub show` also gives its own, which count a
// run's note as a note).
import type {HubFileTypeCounts} from '@paperboatlab/ui/hub';

export function counted<H extends {notes: number; runs: number; models: number; files: number}>(holds: H, types: HubFileTypeCounts): H {
  const {notes, runs, models, media, others} = types;
  return {...holds, notes, runs, models, files: notes + runs + models + media + others};
}
