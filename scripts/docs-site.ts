// node scripts/docs-site.ts <folder>: exports Paperboat's docs (docs/) into <folder>, failing on what `--check` finds (a
// link to nothing, a help id no page documents). The Malachite that does it is the one the kit pins for every app
// (`@paperboatlab/ui/docs-site`; MALACHITE=<a built checkout> for another).
import fs from 'node:fs';
import {docsSite} from '@paperboatlab/ui/docs-site';

const {version} = JSON.parse(fs.readFileSync('apps/launcher/package.json', 'utf8')) as {version: string};
await docsSite('docs', process.argv[2], version);
