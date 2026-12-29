# Releasing an independent LLFX

**Clear distribution rights first.** [SDK licensing and firmware review](LLFX-LICENSING.md)
explains the current hold on proprietary combinations. Prebuilt describes
how a package was produced. It confers no license. Do not import a private
product into a public checkout until the release and notices are approved.

## Public contract

The format-1 [active catalog](../web/modules/catalog.json) remains authoritative.
`origin` still identifies the COMPUTE family. Omitted `distribution` or
`"source"` requires exactly one Make source manifest. Use the existing
source build, reproducibility checks, fixture tests and catalog command for
those entries. No fallback is allowed when a source is missing.

`"distribution": "prebuilt"` requires one regular file at
`web/modules/prebuilt/<eight lowercase hex ID digits>.llfx`. Only listed
images belong there. The catalog holds the public license identifier and
text, ID, version, SHA-256, ABI, minimum firmware, parameter count, UI version,
memory requirements, name, category, panel button and original release date.
The image supplies the LCD name, canonical category tag, parameters and UI.
The minimum is the supported feature floor for this channel, starting at
0.8.8, raised for widget hints, ABI 1.6 and GRAPH. Release only against
tested capabilities. Revisit these checks if a module needs a new service.
The editor still probes device capabilities at installation.

## Private release

1. Keep sources, models, training and measurement data, dependency revisions
   and licenses, compiler digest, build recipe, exact SDK commit, tests,
   symbols and reports private. Review the [SDK allowlist](../sdk/llfx/LICENSE.md)
   and the full dependency closure. Keep legal approvals and the release
   hash in the private record. Obtain permission for the terms, independent
   binary distribution and any embedded data.
2. Build clean release images twice with pinned inputs. Compare bytes, inspect
   sections, strings and embedded data, and exclude diagnostic code, paths,
   notes, models and development fixtures. Native LLFX code and constants
   are readable. CRC and SHA do not prove build type, safety or authorship.
   Never embed anything that must stay secret. Test controls, saved presets,
   updates, CPU, split jobs, memory and sound with appropriate stimuli in
   strict COMPUMULATOR and on the target pedal.
3. Export just the approved image and a UTF-8 approval JSON to a clean
   directory outside the public tree via a trusted channel. Generate the
   approval from the reviewed release record, independently of the importer.
   Verify the approval's origin privately. Its exact fields are shown below.
   Replace all example values. Use decimal positive 32-bit ID and version,
   a lowercase SHA-256, a single SPDX identifier or LicenseRef, and the full
   public terms and required notices (including MIT where applicable).

```json
{
  "build": "release",
  "id": 305419896,
  "version": 1,
  "sha256": "<64 lowercase hex digits>",
  "license": "LicenseRef-Example",
  "licenseText": "<approved public terms and notices>"
}
```

## Public import and checks

Use a fresh branch at current main for one release. Keep private repository
history, credentials and download jobs out of this checkout. With the example
ID above, run these commands from the repository root.

```sh
node tools/catalog-module.mjs --prebuilt /release/effect.llfx /release/approval.json
node tools/llfx-distribution.mjs --refresh
node tools/llfx-distribution.mjs
node tests/agent_llfx.mjs origin/main --strict
python3 tools/agent_checks.py --plan --base origin/main
python3 tools/agent_checks.py --base origin/main
git add -- web/modules/prebuilt/12345678.llfx web/modules/catalog.json web/modules/controls.json
git diff --cached --stat
node tools/catalog-module.mjs --check-staged /release/effect.llfx /release/approval.json
```

Review the staged catalog and notices before committing. The final guard
allows only the approved image, its catalog change and derived controls.
It verifies the index against the handoff and checks generated files.
Keep the index unchanged through commit. Never stage a directory or upload
a build tree. Submit only the reviewed commit. For updates keep the ID,
increase the version, preserve saved coordinates and check migration and
downgrade privately. The importer retains `addedAt`. Compare with latest
main again before merging, especially during parallel firmware development.

The public checks join the catalog to Make, validate the ABI, CRC, digest,
UI, parameter ranges, memory and Recommended compatibility, then exercise
installation and update through the virtual Sound Editor. The strict check
uses the current Recommended Legacy package, requires actual execution and
checks deadlines. Silent defaults are allowed for MIDI and generator modules.
This smoke test cannot establish audio quality or resource headroom for every
route. No private source or credentials are used. Captures are temporary.

The existing [Pages publisher](../tools/publish-web.sh) compares against
the deployed inventory, refreshes controls and the approved Basic Pack,
and exports the offline library. Prebuilt packages stay outside the Basic
Pack. The public catalog, package download, installation and updates use
the same editor paths as source releases. After authorized deployment,
verify the live catalog and package digest. Roll back by shipping a tested
higher version under the same ID.

For a rehearsal without publishing, run `node tests/prebuilt_llfx.mjs --strict`.
It re-identifies a public test copy in temporary storage and exercises two
versions, failed imports, staging, editor state, checksum and offline export.
