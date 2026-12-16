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
test bounded writes and re-enumeration in an isolated Windows environment,
and confirm that only a native DFGT is passed to the force-feedback broker.
Disconnect motor power for initial USB-only identity experiments, if the
wheel enumerates without it. Do not send torque commands during discovery.

A physical DFGT has been observed in Windows with native PID C29A and USB
revision 1322. The regression suite checks that native identity and the
hypothetical shared compatibility identities at the same revision. The latter
are synthetic tests, not observations of a cold-start mode transition.

### Cold-start validation gate

Use an independent Windows test installation without Logitech Gaming Software,
with the Microsoft HID stack and security settings left enabled. Do not remove
legacy packages from a working system to obtain this evidence. Start with the
wheel's USB and motor power disconnected. If the device supports enumeration
on USB power alone, connect USB only and record VID/PID/revision and HID report
capabilities without writes. Otherwise defer until a controlled powered test
with a clear steering area and accessible power disconnect. Record the actual
initial identity, whether native mode is automatic, and whether re-enumeration
occurs. No mode-switch or force-feedback writes are authorized by this test.
