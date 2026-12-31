#!/usr/bin/env bash
# usage: tested.sh (this folder's action runs it) : writes queued=true|false to $GITHUB_OUTPUT. True only for a push to
# main whose very commit ($GITHUB_SHA) has a green run of ci.yml by the merge queue: the queue tests what goes into main
# as it goes in, so main's run need not run those jobs again. A pull request's run doesn't count. When GitHub can't be
# asked, it is false, and the run does everything.
set -uo pipefail
queued=false why="not a push to main"
if [ "$GITHUB_EVENT_NAME" = push ] && [ "$GITHUB_REF" = refs/heads/main ]; then
  if url=$(gh api "repos/$GITHUB_REPOSITORY/actions/workflows/ci.yml/runs?head_sha=$GITHUB_SHA&event=merge_group&status=success" \
    --jq '[.workflow_runs[] | select(.event == "merge_group" and .conclusion == "success" and .head_sha == env.GITHUB_SHA)][0].html_url // ""'); then
    if [ -n "$url" ]; then
      queued=true why="the merge queue's run of this commit is green: $url"
    else
      why="the merge queue has no green run of $GITHUB_SHA"
    fi
  else
    why="GitHub couldn't be asked"
  fi
fi
echo "queued=$queued" >> "${GITHUB_OUTPUT:-/dev/null}"
echo "queued=$queued: $why" | tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}"
