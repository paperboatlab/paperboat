// node scripts/docs-offline.ts <export>: Paperboat's docs export (docs/, which scripts/docs-site.ts writes) reads with no
// connection. The check is the kit's, the same for every app (`@paperboatlab/ui/docs-offline`): no file loads from
// another host, every help id of docs/export/ has its page (the CLI's, the Launcher's and the kit's messages), and the
// reader, in Chrome with every other host refused, goes where this says. Here are Paperboat's own pages and words.
import {docsOffline} from '@paperboatlab/ui/docs-offline';

await docsOffline(process.argv[2], {
  contents: {rows: [/^Use the Launcher$/, /^Manage stations$/], page: 'guides/launcher/stations.html'},
  search: {words: 'update channel', page: 'guides/install/channel.html'},
  link: {on: 'guides/launcher/stations.html', name: 'The Stations page', to: 'reference/launcher.html#stations'},
  help: {'launcher.page.packages': 'reference/launcher.html#packages'},
  messages: ['launcher', 'kit', 'paperboat'],
  hub: 'docs',
});
