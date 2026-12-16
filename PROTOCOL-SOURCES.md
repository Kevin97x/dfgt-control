# DFGT protocol sources

The protocol implementation is based on independently published interoperability
information and is validated against the connected hardware before use.

Primary references:

- Linux `hid-lg4ff`:
  <https://github.com/torvalds/linux/blob/master/drivers/hid/hid-lg4ff.c>
- `new-lg4ff`:
  <https://github.com/berarma/new-lg4ff/blob/master/hid-lg4ff.c>
- Microsoft DirectInput `DICONDITION` semantics:
  <https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416601(v=vs.85)>

Known DFGT facts used by the implementation:

- Native USB identity: `VID_046D&PID_C29A`.
- HID output report: report ID `0x00` plus a seven-byte payload.
- Range command: `F8 81 <degrees-low> <degrees-high> 00 00 00`.
- Stop all: `F3 00 00 00 00 00 00`.
- Stop slot one: `13 00 00 00 00 00 00`.
- Constant force in slot one: `11 08 <level> 80 00 00 00`.
- Spring, damper and friction use the wheel's native condition-effect slots.
- DirectInput condition coefficients are signed: negative coefficients produce
  restoring/resisting force for spring, damper and friction effects.

No Logitech binaries, SDK files, firmware or private signing material are
redistributed by this project.


## Native-mode preparation

The original Windows agent currently looks for the native product ID only.
Compatibility identities C294 and C298 are shared by multiple wheel models.
The USB device revision must be considered before selecting a mode-switch
command. The public Linux wheel-identification data describes the DFGT 13xx
revision family and a known overlapping G29 1350–1357 revision range.

References:
- Linux wheel identification and mode-switch protocol:
  <https://github.com/torvalds/linux/blob/master/drivers/hid/hid-lg4ff.c>
- Windows USB revision in hardware IDs:
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/install/standard-usb-identifiers>

The independent C++ header DfgtNativeMode.h classifies these identities and
serializes the two eight-byte reports (including report ID zero) for offline
testing. A compatibility candidate is not proof of physical model identity.
Native PID is a current USB identity, not proof of the underlying model.

No live HID writes, automatic mode transition, agent behavior change or
driver removal is included. Before enabling transport, verify the revision
and HID report length on real hardware, reject ambiguous/multiple targets,
test bounded writes and re-enumeration on a reviewed recoverable Windows environment,
and confirm that only a native DFGT is passed to the force-feedback broker.
Disconnect motor power for initial USB-only identity experiments, if the
wheel enumerates without it. Do not send torque commands during discovery.

A physical DFGT has been observed in Windows with native PID C29A and USB
revision 1322. The regression suite checks that native identity and the
hypothetical shared compatibility identities at the same revision. The latter
are synthetic tests, not observations of a cold-start mode transition.

### Cold-start validation gate

Use a reviewed recoverable Windows installation without legacy Logitech Gaming Software,
with the Microsoft HID stack and security settings left enabled. Follow the in-place
migration checkpoints in docs/MIGRATION.md if legacy software is present. Start with the
wheel's USB and motor power disconnected. If the device supports enumeration
on USB power alone, connect USB only and record VID/PID/revision and HID report
capabilities without writes. Otherwise defer until a controlled powered test
with a clear steering area and accessible power disconnect. Record the actual
initial identity, whether native mode is automatic, and whether re-enumeration
occurs. No mode-switch or force-feedback writes are authorized by this test.

### Reference compatibility-mode observation

After approved manual in-place cleanup, Secure Boot and HVCI are active.
The reference wheel enumerated after powered connection as C294 revision
1322 (USB and HID), both Started with Microsoft input.inf; hidgamepad.inf
extension present, no legacy filters in the reported stacks. The previously
observed C29A identity had the same revision. No native transition or actual
axis/force behavior is established by enumeration alone.

DfgtHidCapabilities is a standalone diagnostic built in x64 and x86. It opens
only matching exact HID instance prefixes with zero desired access, checks
HID attributes and reports top-level usage and report byte lengths via
HidD_GetPreparsedData/HidP_GetCaps. It sends no output reports and is not
included in the installed runtime. Hosted CI only tests the no-wheel path.
A physical report, validated upstream command sequence and reviewed bounded
transport are required before authorizing a live switch. Multiple collections
or a different revision/length require separate review.

### Controlled native-mode transport probe

Physical capabilities confirmed on C294 revision 1322: joystick usage 1/4,
input/output lengths 8, feature length 0, one HID collection. The public
Linux hid-lg4ff EXT_CMD9 DFGT sequence confirms the existing two vectors:
reset-mode policy then DFGT mode with detach. Windows WriteFile is used
for HID output (Microsoft Learn, Sending HID Reports).

DfgtNativeModeProbe is a separate lab executable, preview by default. It
requires exactly one matching collection (rejects other C294/C298/C29A
collections), the exact measured identity and capability profile, and a
single output value capability with report ID zero. It checks the opened
write handle again. Only explicit --switch-1322 may submit the two existing
mode reports, once each, in order, and only if the first completes in full.
No range/force reports, retry, automatic switch or fallback transport.
The two-second wait per pending write requests cancellation on timeout;
completion drain can take longer and is not an absolute kernel deadline.
A detach can interrupt the second completion: inspect PnP rather than
retry. Even two successful writes are not proof of native enumeration.
Close games/joy.cpl; disconnect other wheels; keep the steering area clear
and power disconnect accessible. Separately approve the physical switch.
USB reset/power cycle may return the wheel to compatibility mode. Verify
native PID/revision, Microsoft stacks and HVCI after the test. No firmware
flash, kernel driver or installed runtime changes. Hosted CI only tests
no-wheel enumeration, not transport or re-enumeration.
