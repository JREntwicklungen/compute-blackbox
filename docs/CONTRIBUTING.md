# Contributing to COMPUTE

## Welcome

Musicians, developers, DSP engineers, designers and Black Box owners are all welcome here. You can help without writing code. If a delay sounds great at home but gets lost in a live mix, tell us what you played and what you heard. Independent experiments, forks and measurements on your own pedal help us discover things we might miss.

## How development works

We develop upcoming versions and run experiments privately. The public repository contains published source code, releases, tools and documentation. We welcome [Issues](https://github.com/alexknip-volgastimme/compute-blackbox/issues) and [Pull Requests](https://github.com/alexknip-volgastimme/compute-blackbox/pulls). Start your changes from the public `main` branch. Before taking on a large project or changing the architecture, please open an issue to discuss the direction. Related work may already be underway.

## Ways to contribute

- Report a bug, suggest a feature or share musical feedback. Demos, audio clips and level-matched comparisons are especially helpful.
- Test on hardware and share measurements with enough detail for someone else to repeat them.
- Improve DSP, performance or firmware, or build a new LLFX effect.
- Make the Sound Editor or Installer easier to use, improve the documentation or show us what you tried in a fork.

## Reporting bugs

Include whatever helps us reproduce the problem. It’s fine to leave gaps.

- Firmware version, build ID and hardware profile if known
- Steps to reproduce, what you expected and what happened
- Relevant diagnostics and a preset or minimal example, if useful
- Operating system and browser for web tool issues

Remove personal information from logs and screenshots. Never post a full device backup.

## Pull requests

Keep each PR focused on one change. Explain the goal, how your solution works and what you tested. Leave unrelated refactoring for another PR and preserve compatibility where it matters. Include screenshots for visual changes and before-and-after measurements for performance claims.

You don’t need a physical pedal to contribute. Label emulator results and physical measurements separately so readers know where each result came from.

## AI-assisted development

We welcome Codex, Claude Code and similar tools. As the PR author, you’re responsible for the changes. Make sure you understand their purpose, can explain your approach and describe the checks you ran. We apply the same quality standards however the code was written.

## Engineering priorities

Aim for musically useful sounds, intuitive controls and predictable behavior on stage. Keep latency low, audio uninterrupted and CPU and memory use efficient. Preserve compatibility with existing hardware and presets. For audio engine changes, check latency, CPU load, SRAM and Flash usage, and DMA behavior where possible.

## Developing LLFX

Explore the [LLFX SDK](../sdk/llfx/README.md) and [module examples](../modules/). The [build instructions](../README.md#develop-for-compute) cover setup and test commands. Use [COMPUMULATOR](COMPUMULATOR.md) and the [DSP profiling guide](DSP-PROFILE.md) to test your effect and measure its cost.

For independent releases, follow the [Community Library submission guide](https://github.com/alexknip-volgastimme/COMPUTE-community/blob/main/CONTRIBUTING.md) and open a source PR in [COMPUTE-community](https://github.com/alexknip-volgastimme/COMPUTE-community). The editor lists the developer and links to the project. We also welcome proposals for the official library here. Each effect gets a separate review for sound and implementation quality, resource use, licensing and ease of use.

## Review and attribution

The maintainer is responsible for architecture, artistic direction, compatibility and what ships in official releases. Proposals may be accepted, adapted, deferred or declined. We can’t guarantee a review date or inclusion in a release. When we integrate your work, we preserve authorship and credit your contribution, including when we carry it into private development.

## Licensing

Submit changes under the existing license of the component you’re editing. COMPUTE application and integration code uses [GPL-3.0-only](../LICENSE). Check [NOTICE.md](../NOTICE.md), file headers and component licenses for exceptions. Keep applicable notices intact. Proprietary third-party components need separate review before inclusion.
