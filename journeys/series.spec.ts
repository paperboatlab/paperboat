// A step test recorded in Simplicial with To series, played back in Julix with `simulate(…; data)`: the same bits
// (julix#265). The rig is paperboat-examples' train pantograph, whose flows record.psf and replay.psf use both blocks.
import {execFileSync} from 'node:child_process';
import {cpSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {bin, env, examples, expect, knownBug, openFolder, root, shot, test} from './lib.ts';

const RIG = '10-train-pantograph-cpp';
/** JulixBase with From and To series (JulixBase.jl#38, #39), added as a user adds a package from its repository. */
const JULIXBASE = '871206130496245cf9f1e28c3568828079a1ad97';

/** Plays Simplicial's recorded force back into the rig and compares the contact force with the one Simplicial
 *  recorded, every time and value by its bits. One line, `<samples> <same>`, or the error. */
const PLAY = `said = try
    @eval using JulixBase
    @eval begin
        st = JulixBase.load_station(joinpath(@__DIR__, "rig.pst"))
        flows = joinpath(@__DIR__, "${RIG}", "flows")
        force = load_results(joinpath(flows, "out", "force.pbr"))["force"]
        played = simulate(st, joinpath(flows, "replay.psf"); data = Dict("played" => force))["contact"]
        recorded = load_results(joinpath(flows, "out", "contact.pbr"))["contact"]
        bits(s) = (reinterpret.(UInt64, s.t), reinterpret.(UInt64, s.value))
        string(length(recorded.t), " ", bits(played) == bits(recorded))
    end
catch e
    sprint(showerror, e)
end
write(joinpath(@__DIR__, "parity.txt"), said)
`;

test('a step test recorded in Simplicial plays back in Julix bit for bit', async ({open, launcher}, info) => {
  test.setTimeout(2_400_000);
  const dir = join(root, 'work', 'series'),
    rig = join(dir, RIG),
    parity = join(dir, 'parity.txt');
  rmSync(dir, {recursive: true, force: true});
  mkdirSync(dir, {recursive: true});
  // the user's own copy: To series writes nothing into the examples
  cpSync(join(examples, 'simplicial', RIG), rig, {recursive: true, filter: from => !from.endsWith('/build')});
  writeFileSync(join(dir, 'play.jl'), PLAY);
  // as typed in the folder; the first run pulls the build image and builds the rig's module
  const typed = (argv: string[]) => execFileSync(bin, argv, {cwd: dir, env, timeout: 900_000, stdio: ['ignore', 'pipe', 'pipe']});

  knownBug('julix#265', 'no From series or To series blocks', {simplicial: '0.12.2'});
  // Paperboat builds the rig's module: its build image's engine has to have the blocks too
  knownBug('julix#265', 'its module build image has no From series or To series blocks', {paperboat: '0.12.2'});
  typed(['run', `${RIG}/flows/record.psf`]);
  for (const f of ['force', 'contact']) expect(existsSync(join(rig, 'flows/out', `${f}.pbr`)), `${f}.pbr`).toBe(true);
  typed(['pack', RIG, '--out', join(dir, 'rig.pst')]);
  // Julix's session has no network: the package is installed before it starts
  typed(['package', 'add', 'julia', `https://github.com/paperboatlab/JulixBase.jl@${JULIXBASE}`, '--yes']);

  const page = await openFolder(launcher, await open('julix'), dir);
  await page.getByRole('treeitem', {name: 'play.jl'}).click();
  await page.locator('.cm-content').first().waitFor();
  await page.keyboard.press('F5');
  // a first session precompiles the package first
  await expect.poll(() => (existsSync(parity) ? readFileSync(parity, 'utf8') : ''), {timeout: 900_000}).not.toBe('');
  await shot(page, info);
  expect(readFileSync(parity, 'utf8')).toBe('301 true'); // 5 s at 60 samples a second, both ends
});
