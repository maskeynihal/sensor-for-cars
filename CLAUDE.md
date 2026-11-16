@AGENTS.md

## Claude Code specifics

- Slash commands in `.claude/commands/`:
  - `/new-project`: asks the questions, then scaffolds
  - `/hw-test [project]`: native tests, plus Wokwi if a token is set
  - `/hw-sim [project]`: Wokwi scenarios
  - `/hw-promote [project]`: gated sim → firmware
  - `/hw-upload [project] [port]`: flash the real board, only when the user asks
  - `/adr <title>`: new ADR
  - `/idea <title>`: new idea note
- Subagents in `.claude/agents/` (model in frontmatter):

  | Agent | Model | Job |
  |---|---|---|
  | `firmware-dev` | opus | Edit sim-copy sketch, prove with `make test` |
  | `hardware-engineer` | opus | 12 V power, sensor interfacing, wiring/BOM review |
  | `firmware-reviewer` | opus | Read-only review vs hard rules + embedded pitfalls |
  | `test-engineer` | sonnet | Native tests, mocks, boundary + mutation checks |
  | `wokwi-sim` | sonnet | diagram.json, custom chips, shims, scenarios |
  | `parts-researcher` | sonnet | Datasheets, libraries, Wokwi support (sourced, read-only) |
  | `docs-keeper` | sonnet | ADRs, ideas, project docs |
  | `test-runner` | haiku | Run test/build/drift, terse status |

  No agent uploads. Promote/upload stay with the main session and the user.
- Use AskUserQuestion for the new-project questions. Ask them in one batch, not one by one.
- When you report results, quote the `N passed, M failed` lines and the flash/RAM % from the build. If Wokwi or upload
  didn't run, say so plainly.
