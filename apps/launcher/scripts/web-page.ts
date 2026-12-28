// `node web-page.ts <folder>`: builds a shared hub's page in a browser (page.ts) into the folder. apps/share's build runs
// it: the gateway serves the page from beside its program.
import {buildWebPage} from './page.ts';

await buildWebPage(process.argv[2]!);
