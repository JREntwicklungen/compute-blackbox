# Experimental NAM / USB qualification

Based on the original-ASRC matrix at 47a9a42: 96/104 cases passed, both
profiles and both USB rates. NAM + CAB Short + duplex (OUTPUT and DI+WET)
passed at DMA8/16/32, failed at DMA64 with endpoint underruns. This is
simulator evidence, not physical hardware qualification.

The experimental admission now refuses NAM with USB if the locked DMA
is unknown or exceeds 32 frames. NAM retains CPU1; USB uses the existing
CPU0 fallback. Other worker exclusions (Long CAB, wet effects/tails,
second NAM), measured admission and recovery remain unchanged. No ASRC
changes are merged from the separate optimization branch.

DI+WET uses raw ADC left and the pre-Master physical mono/left graph signal
before USB output monitoring. The existing host tests check exact packing,
clipping, monitor independence and persistence. The extended simulator
cases exercise ten seconds of asymmetric input, both USB rates, and
enabling NAM via a scene during live USB with CAB already active. The
capture activity check is not a sample-aligned comparison against the
physical output; the latter remains open.

The strict resource limits are unchanged; Pages deployment remains blocked.
Long-duration physical duplex, multiple actual models, reconnect, live
module insertion, endpoint timing, and calibrated analog/USB equivalence
remain required before publication. DMA64/128 and CAB Long are not qualified.
