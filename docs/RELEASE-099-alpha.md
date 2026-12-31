# COMPUTE 0.9.9-alpha

This alpha focuses on how quickly the pedal responds when you switch presets, change scenes or bring effects back into the chain.

## Playing

On Legacy, compatible DMA changes can be much faster. COMPUTE keeps the audio clock generator and amplifier enabled while it changes the block length. It checks the input and output banks before fading back in. A failed check still triggers the full protected restart. Modern uses the existing restart sequence pending independent hardware testing.

MINIMAL favors the shortest available latency. AUTO SAFE and fixed sizes remain available under BASE LATENCY. Adaptive DMA remembers recent measurements in RAM, waits for a musical pause before reducing the block size, and can raise it again under load. A scene that brings back one resident effect now uses the same recent measurements as the bypass switch.

The first cold DSP call gets a protected start. Reading the effect library can resume a compatible audio path without a full restart.

On a static CHAIN screen, the pedal reuses the diagram between changes. Button and encoder polling continues at the same rate.

## Editing and effects

CHAIN shows split paths in two rows. Sound Editor includes Community Library Alpha. NEBELMASCHINE v19 reduces processing cost while keeping the 48 voices, DENSITY range, preset values and MIDI assignments. Existing v18 users can choose Update in Sound Editor. The 48-effect Basic Pack includes FLÜRESCENT MICRO v6 again.

## Updating and returning

The Installer offers 0.9.9-alpha as Current and 0.9.7 as Previous. Leave Basic Pack and Clean install unchecked to keep your library during a normal firmware update or return. Installing Basic Pack separately replaces installed effects. Back up your data before testing.

## Known limitations

A cold graph may take longer to load than a repeat visit. Heavy graphs at short block sizes can exhaust their processing window. A protective restart may interrupt audio. The Legacy clock behavior is inferred from controller state and audio captures. Individual clock edges have not been measured.

An effect may need a larger continuous block of memory than is available in TEMP. If adding it fails, save any edits and load a smaller preset before opening TEMP again.
