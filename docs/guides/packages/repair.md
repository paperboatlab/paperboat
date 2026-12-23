# Repair packages

Use this when something is missing, stale or recorded but not there.

## Steps

1. Open **Packages** and the **Developer** tab.
2. Read **Doctor**'s list. Press **Check again** to look once more.
3. Press **Repair**.

## What you see when it worked

Doctor reports no problems.

## Variations

- **In a terminal.** `paperboat package doctor`, then `paperboat package doctor --fix`. It exits 1 while something is left to fix.

## If it doesn't work

- Doctor never deletes a part. It says when you should remove a package and install it again.
- A toolkit that lacks a compiler or a plugin keeps waiting; **Doctor** says why.

## See also

- [Troubleshooting](../../troubleshooting.md)
