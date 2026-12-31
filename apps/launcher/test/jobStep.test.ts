// An app card's pill says the step of a command in a few words, never its line: the lines are src/cli/main.cpp's.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {jobStep} from '../src/jobStep.ts';

const said = (line: string, command = 'app update julix') => jobStep(command, line).label;

test('the check against your packages', () => {
  assert.equal(said('checking https://github.com/paperboat-test/a-long-named-add-on.git against your packages (julia)…'), 'checking');
  assert.equal(said('checking JuliaControl, Plots against your packages (julia)…'), 'checking');
});

test('a runtime package added or removed', () => {
  assert.equal(said('adding https://github.com/x/y.git for every folder (julia, network allowed for this step)…'), 'adding');
  assert.equal(said('removing JuliaControl from every folder (julia)…'), 'removing');
});

test('a runtime pulled, a container engine started', () => {
  assert.equal(said('pulling julia…'), 'downloading julia');
  assert.equal(said("starting podman's machine podman-machine-default…"), 'starting podman');
});

test('a download, counted or not', () => {
  assert.equal(said('downloading julix.plugin.wasm'), 'downloading');
  assert.deepEqual(jobStep('app update julix', 'downloading julix-1.2.0-linux-x86_64.tar.gz: 12.3 of 45.0 MB'), {
    label: 'downloading 12.3 of 45.0 MB',
    labels: ['downloading 45.0 of 45.0 MB'],
  });
  assert.equal(said('downloading paperboat.rpm: 0.0 of 45.0 MB'), 'downloading 0.0 of 45.0 MB');
});

test('a cut update that opening an app finishes, maybe another app', () => {
  assert.equal(said('Finishing the update of Simplicial…', 'app open julix --start --no-open'), 'finishing the update of Simplicial');
  assert.equal(said("Finishing the add-ons' install", 'app open julix --start --no-open'), "finishing the add-ons' install");
});

test('waiting for a host that says nothing yet', () => {
  assert.equal(said('paperboat: waiting for github.com, 2 min at most'), 'waiting');
});

test("a line with no step in it is the command's own word", () => {
  for (const line of [
    '',
    'installed julix 1.2.0 (package julix, index lab) · paperboat app open julix',
    'julix 1.2.0 installed (package julix, index lab)',
    'updated julix 1.1.0 → 1.2.0',
    '  julia-package JuliaControl (shared with another package)',
    'installed the waiting app package julix-addon scopes of package julix → julix',
    'removed julia-package Plots 1.0.0: it came with julix',
    'leaving Plots 1.0.0: it was there before Paperboat added it',
    'paperboat: julia not pulled (no network); it is pulled when first used',
    'paperboat: index lab is offline: using the copy from 2026-12-20',
    'paperboatd 0.16.0 still runs, not 0.17.0 as this paperboat: 1 runtime in it; paperboat daemon stop restarts it and ends that runtime',
    "podman's machine podman-machine-default didn't start: exit 125",
    'podman has no machine yet: `paperboat runtime machine init` makes one (936 MB to download)',
    'problem: julia-package Plots 1.0.0 is yours, from https://github.com/x/y.git',
    'Resolving package versions...',
    'see https://pkgdocs.julialang.org/',
  ])
    assert.equal(said(line), 'updating', line);
});

test("the command's own word, for each command a card runs", () => {
  assert.equal(said('', 'app install julix'), 'installing');
  assert.equal(said('', 'app install julix --from /home/u/src/julix'), 'installing');
  assert.equal(said('', 'package install julix'), 'installing');
  assert.equal(said('', 'app update julix'), 'updating');
  assert.equal(said('', 'package update julix'), 'updating');
  assert.equal(said('', 'app uninstall julix'), 'removing');
  assert.equal(said('', 'package remove julix'), 'removing');
  assert.equal(said('', 'app stop julix'), 'stopping');
  assert.equal(said('', 'app open julix --start --no-open'), 'opening');
  assert.equal(said('', 'package info julix'), 'working');
  assert.equal(jobStep('app update julix').label, 'updating');
});
