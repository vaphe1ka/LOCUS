# Chart difficulty — V7

Uncapped, chart-only physical execution difficulty. Each event represents a
simultaneous mask of one or two of four keys. No geometry, BPM notation,
grid, skin, keyboard layout, reading or judgement-window modifier contributes
to stars. The shared core is authoritative for editor, library and worker: [chart_difficulty.cpp](../src/core/chart_difficulty.cpp), [strain primitives](../src/core/input_strain_primitives.h).

## Input strain

Use exact elapsed song timestamps divided by clock rate. Every state decays
by exp(-dt/tau) before its new impulse. Absent previous timestamps mean
infinite gap. Define P(t,a,p)=(a/(t+0.04))^p.

- Execution density (tau=.45): (.20+.65*P(dt,.25,.8))*(1+.5*(keys-1)).
  Singles have weight 1; simultaneous two-key notes have weight 1.5, not 2.
  The timing impulse is unchanged for single-key streams.
- Fingers (tau=.48): four independent states. For each pressed key add
  .10+.75*P(gapSinceLastPress,.20,1.25). The latter term is J_f. Combine as
  .8*max(f)+.2*sqrt(sum(f^2)).
- Coordination (tau=.42): chord .25+.45*P(dt,.25,.8); changed mask
  .12*P(dt,.25,.8); if either adjacent event is a chord,
  .55*P(dt,.20,1.1) per shared key. No transition bonus without a predecessor.
- Rhythm (tau=.45): d(a,b)=2*tanh(max(0,abs(log2(a/b))-.04)/2). Surprise is
  .2*adjacent distance+.8*minimum matching distance over periods 2–4
  with two repetitions of evidence (or adjacent distance without evidence).
  For a gap g, memory M(g)=1/(1+(g/1.5)^6). Weight the surprise by the
  weaker memory of the two adjacent gaps; repetition discounts are also
  weighted by the weakest gap confidence in the matching history.
  Add .45*surprise*P(min(dt,previousGap),.25,.8). Keep eight gaps;
  rests disconnect evidence gradually, with no reset at 1.5s.
- Stamina (tau=6): add (1+.25*(keys-1)+.35*sum(J_f))/6 to an endurance
  state E, report .5*(E-2+sqrt((E-2)^2+.25^2) -(sqrt(2^2+.25^2)-2)).
  This smooth reserve is zero at rest and has no density activation boundary.
  Silence permits recovery.

## Aggregation

For every event combine concurrent skill values into local strain
L=sqrt(.40*S²+.28*F²+.12*C²+.12*R²+.08*T²).
Take the largest L in each occupied 400ms section aligned to the first
event. Sort these scalar peaks descending. For q define
A(q)=sqrt((1-q)*sum(q^j*peak[j]^2)).
D=.15*maxPeak+.60*A(.90)+.25*A(.985).
Stars=1.8*D^.85. Empty chart=0. Per-skill aggregates use the same D
function but remain raw diagnostic loads; they are not added into stars.
The timeline displays the same combined section maxima before aggregation.

No division by section count, so adding easy tail sections cannot dilute
existing peaks. Short bursts, sustained streams, jacks and chordjacks
differ naturally. Complexity O(n+m log m), with bounded key/rhythm state
and m occupied sections. Reading, 1.8s NPS/KPS and peak density remain
diagnostics only.

## Continuous response versus discrete representation

The estimator has no Easy/Hard NPS or KPS bands. Recovery constants,
reference gaps, skill weights and the soft reserve are provisional response
scales, not physiological limits. The .04 log-ratio deadband prevents
integer timestamp rounding from inventing rhythm strain; 400ms sections,
eight history gaps and 256 timeline bins bound representation/work.
Section maxima and percentile telemetry are discrete measurements, not
difficulty thresholds. The separate reading diagnostic now uses continuous
age/proximity and urgency decay; active-time coverage and peak telemetry
have soft shoulders. The desktop rule now forbids direct 180-degree
reversals. READ uses angular weights 0, 2/3, 1/3 and 1 for 0, 45, 90
and 135 degrees respectively, times urgency, plus the existing continuous
local overlap component. The 45-degree diagonal transition is weighted
more strongly than the right-angle corner for visual reading. Legacy reversals remain inspectable
at the same angular ceiling without a special surcharge. The catalog
cache is invalidated on this diagnostic change. These diagnostics still
have no effect on stars or PP; V7 and Performance V4 remain compatible
with previously stored competitive results.

## Calibration

Initial heuristic, not a measured model of human motor skill. Synthetic
120-event patterns at 125ms: roll about 4.5, trill 4.7, jack 5.7,
chordjack 8.3 stars. Slow 1000ms patterns are below one star.
The two calibration charts supplied for development evaluate to about 1.73
and 2.60 stars; no chart-specific adjustment or authored labels enter the
formula. Matched-density legal patterns also compare shared-key 45-degree
chord/single transitions with disjoint 135-degree transitions, and
90-degree alternating diagonal anchors with a four-diagonal roll at
75–150% rates. Physical key reuse, not turn angle, determines the rating.
Older fixtures with reversals are retained for SDK/legacy compatibility.
Broader real-player calibration remains necessary.

HT/DT recompute exact time; NC/DC do not change strain independently.
Mirror preserves physical rating, Random is evaluated on the transformed
key sequence. Rotation, uniform timestamp shift and reticking without
changing inputs preserve rating. EZ/HR only change judgement windows.

Ratings are derived, not stored in chart JSON. The editor cache and
library index use this core. Closing MODS schedules a background catalog
batch and publishes the whole matching rating snapshot atomically.
[Performance V4](PERFORMANCE.md) uses V7 stars and retains the coefficient of 1.2.
Earlier difficulty/PP versions remain history, not current PP.
