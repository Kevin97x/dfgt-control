# DFGT native HID input mapping

Validated on the connected Logitech Driving Force GT in native
`VID_046D&PID_C29A` mode on 2026-07-29. The decoded capture uses Windows
`HidP_*` parsing. Because `WmFilter` is currently loaded, its preparsed
descriptor cannot yet be treated as the unmodified hardware descriptor.

## Axes and POV

| HID usage | Physical control | Native range | Observation |
| --- | --- | ---: | --- |
| X | Steering wheel | 0..16383 | Left stop 0, centre about 8192, right stop 16383 |
| Y | Reserved/fixed | 128 | Did not move during either pedal sweep |
| Z | Combined pedals (filtered descriptor) | 0..255 | `WmFilter` exposes a combined axis |
| Hat switch | D-pad | null, 0, 9000, 18000, 27000 | Up, right, down, left |

Before removal, the Logitech-filtered decoded view combined the pedals. A
read-only raw capture with an ordered accelerator-then-brake sweep proved that
the device nevertheless reports two independent, active-low pedal bytes:

| Raw byte offset | Physical control | Released | Fully pressed |
| ---: | --- | ---: | ---: |
| 7 | Accelerator | `FF` | `00` |
| 8 | Brake | `FF` | `00` |

The accelerator sweep occupied about 1.86–5.65 s and changed byte 7 while byte
8 stayed at `FF`. The brake sweep occupied about 7.87–9.78 s and changed byte
8 while byte 7 stayed at `FF`. Therefore pedal combination belongs to the
current Logitech-filtered descriptor/path rather than the raw device report.
After removing `WmFilter`, the inbox HID descriptor changed from a 10-byte
input report with five value caps to a 9-byte input report with four value
caps. A WinMM capture then proved the independent public mapping:

| Windows axis | Physical control | Released | Fully pressed |
| --- | --- | ---: | ---: |
| Y | Accelerator | 65535 | 0 |
| Z | Brake | 65535 | approximately 0 |

During the ordered capture, only Y changed for the accelerator and only Z
changed for the brake. X remained centred. The old `Combined pedals` label on
Z was stale per-user Logitech registry metadata and is replaced by the
installer.

## Buttons

| HID button | Physical control |
| ---: | --- |
| 1 | Cross |
| 2 | Square |
| 3 | Circle |
| 4 | Triangle |
| 5 | R1 |
| 6 | L1 |
| 7 | R2 |
| 8 | L2 |
| 9 | Select |
| 10 | Start |
| 11 | R3 |
| 12 | L3 |
| 13 | Right shift paddle |
| 14 | Left shift paddle |
| 15 | Dial press |
| 16 | Plus |
| 17 | Dial clockwise pulse |
| 18 | Dial counter-clockwise pulse |
| 19 | Minus |
| 20 | Horn |
| 21 | PS |

## Evidence

- `hid-decoded-capture.json`: full steering sweep, pedal sweep, POV and buttons
  1..12.
- `hid-buttons-13-21.json`: physical mapping of both paddles, dial controls,
  horn and PS.
- `hid-pedal-baseline.json`: read-only raw input baseline showing both pedal
  bytes at rest.
- `hid-pedals-raw-summary.json`: ordered independent pedal sweep, timing,
  extrema and invariants.
- `post-migration-input-summary.json`: inbox-HID/WinMM independent pedal
  mapping after removal of the Logitech filters.
- Decoder implementation: `sdk-helper/DfgtHidInput.cs`.

## Current DirectInput qualification

The post-migration WinMM mapping above is historical hardware evidence.
For the current installed runtime, use the x64 and x86
`DfgtDirectInputInventory --inspect` inventory and the explicitly
approved `--sample-input` capture described in
[verification tests](docs/VERIFICATION_TESTS.md). The latter checks
independent X/Y/Z motion and all button/POV coverage against actual
DirectInput ranges, without creating effects. It is not a test of the
uninstalled review DLL. Do not infer native report byte offsets from
the pre-migration filtered report. Physical checks remain pending.

DirectInput slots are now discovered from the standard joystick data
format. X remains the reference steering candidate; the separate pedal
sweeps establish the two actual pedal slot names. Do not equate WinMM
Y/Z labels with DirectInput offsets without this evidence.

### DirectInput capture, 2026-12-17

Local a24d9de, installed Alpha 2 registration, native C29A REV_1322,
review broker --diagnostics-no-force and motor supply disconnected as
confirmed by the operator. Both bitnesses enumerate X, Y, Rz with
declared ranges 0..65535. X is the sole FFB actuator. The x64 manual
accelerator phase exercised Rz 0..65535 and the brake phase Y
0..65535 (Rz moved 2080 counts, within the 5% tolerance). The x86
accelerator and brake phases both exercised Rz, leaving Y unchanged;
independent x86 pedals are not yet established. These are DirectInput
slot names, not HID usage or WinMM names.

Both runs covered all cardinal POV positions and neutral. Steering
span was 11466/65535 (17.5%) x64 and 31141/65535 (47.5%) x86; neither
qualified. Initial neutral failed; final neutral values were within
tolerance. Button masks 2018303 and 1494015 cover 17 and 16 of 21,
respectively; missing DirectInput indices 11,13,14,17 in both and
20 additionally on x86. Do not equate indices with physical labels
without explicit verification. Overall qualification failed in both
runs. No physical force measured. Further manual capture required.

### Guided DirectInput capture, 2026-12-17

Local e73b999, same installed Alpha 2 registration and explicitly
approved motor-off setup. Both x64 and x86 manual captures now cover
X steering, Rz accelerator and Y brake independently over the full
declared 0..65535 range. During each isolated sweep the other two
axes remained unchanged. Initial neutral passed after the separate
warmup in both runs. Final steering center and released pedal values
were within the existing tolerance in both runs. Both captured all
four cardinal POV directions and neutral.

| Observation | x64 | x86 |
| --- | --- | --- |
| Steering / accelerator / brake span | 65535 / 65535 / 65535 | 65535 / 65535 / 65535 |
| Button mask | 1571839 (19/21) | 2096127 (20/21) |
| Missing button indices | 11, 20 | 11 |
| POV mask | 341 | 373 |
| Final neutral button mask | 0 | 32 (index 6 observed) |
| Overall strict qualification | false | false |

Index 20 was seen in an earlier x64 capture; operator confirmed the
horn was pressed too late in this x64 run. Cumulative x64 coverage is
20/21, matching current x86 coverage. Operator reports one known
nonworking physical button, but its identity has not been explicitly
confirmed. Index 11 is the sole still-unobserved button in either
architecture; historical HID mapping suggests R3, not proof of cause.
The x86 final-neutral failure was due to button 6 being observed at
least once, not an axis-center failure; whether manually pressed or
an unsolicited signal is unknown. Retain the strict 21-button and
neutral criteria. No complete input qualification, release or game
compatibility claim. Both captures report no effect creation/start;
the supplied current x64 broker log confirms successful open, two
stops, close, zero constants and clean disconnect. Current x86 broker
log not yet supplied. No force fidelity measured.

### Owner clarification and preview limits, 2026-12-18

The owner identified button 11 as the pre-existing physical defect.
Keep the original masks, strict qualification and unresolved initial
or neutral observations. The new read-only preview uses the recorded
inbox WinMM X/Y/Z mapping, checks native identity and three 0–65535
axes, and applies no correction or calibration offset. It has only been
tested with synthetic axis values. WinMM identification and correspondence
to physical controls require an approved motor-off check.
