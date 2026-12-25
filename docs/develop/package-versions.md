# Versions and dependencies

How Paperboat reads a range of versions, and how an app finds out whether you have what a file needs.

## The version rule

One rule reads every range: in a package file, in a flow, and after the `@` of a command.

| Range | What fits |
| --- | --- |
| `^1.2.3` | 1.2.3 or newer, below 2.0.0. `^0.3.1` also takes 0.9.0: before 1.0.0, all versions count as one series |
| `>=1.2.3` | 1.2.3 or newer |
| `<=1.2.3`, `<1.2.3` | 1.2.3 or older; older than 1.2.3 |
| `1.2.3` | That version |
| `>=0.2.0 <0.5.0` | Everything that fits both. A comma between them does as well |
| `*`, or nothing | Any version |

- A version has three numbers. `0.3`, `~1.2.3` and `latest` are not ranges, and nothing fits them.
- A `v` in front and what follows the numbers, such as `-beta.2` or `+build.7`, are left out of the comparison.
- Something without a version, such as a folder of your own, fits every range.

The command, the Launcher and the terminal interface read ranges in the same way, and `tests/data/fits.json` has the cases that all of them must pass.

## What a file needs: `package check`

A file says in its own way what it needs. A flow lists its toolkits, a Modelica model its libraries. The app that opens it reads that and asks Paperboat one question:

```sh
paperboat package check --needs '[{"kind":"toolkit","name":"control","range":"^0.3.1"}]' --json
```

`name` is a part or something that a part provides, such as a block. `have` can be added for a version that the app has by itself. The answer has one row for each need:

| `state` | What it means |
| --- | --- |
| `ok` | You have a version that fits |
| `missing` | You don't have it |
| `old` | You have an older one |
| `newer` | You have one past the range. `why` says whether it is a new major version, with which the file may not work |
| `unknown` | No index has a package with it |
| `unlicensed` | Only a paid package has it |
| `unreadable` | The range can't be read. The other needs are answered all the same |

A row also says which version you have (`have`), where that came from (`from`), and what would help:

```json
"install": { "package": "control", "version": "0.3.1", "update": false, "index": "paperboatlab" }
```

`install` is there only if that install would work. It is `null`, and `why` gives the reason, when

- you have that version already, and its part waits for an app,
- you have a newer version of the package: Paperboat never offers a step back,
- the install would be refused, because it would change something else that you have.

So an app can offer a key with exactly this command, and nobody presses it in vain.

## What a hub needs

A hub names its packages in `.paperboat/hub.toml`:

```toml
[packages]
optimization = "^0.2.0"
mytools      = { path = "packages/mytools" }
```

The first comes from an index. The second lives in the hub and is wanted in exactly the version that its folder has. `paperboat package check <hub folder>` answers as above, with a row for each. If you have a package of the same name from somewhere else, the row says so and stays `missing`, because a package is known by where it came from as well. A path that leaves the hub is refused.

## See also

- **Reference:** [[develop/packages|The package file]], [[develop/package-index|Package indexes]], [[reference/packages|Packages]]
- **Commands:** [[reference/commands/packages#package-check|package check]]
