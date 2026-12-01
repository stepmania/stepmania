#ifndef INPUT_HANDLER_ANDROID_H
#define INPUT_HANDLER_ANDROID_H

#include "InputHandler.h"
#include "RageTimer.h"

#include <android/keycodes.h>
#include <map>
#include <vector>

struct AInputEvent;

/* Keyboard, game controller and touch input from Android's input system.
 *
 * Game controllers are whatever Android reports as SOURCE_GAMEPAD or
 * SOURCE_JOYSTICK: Xbox/PlayStation style pads, arcade sticks, and USB dance
 * pads.  Buttons arrive as KeyEvents (KEYCODE_BUTTON_*) and sticks, triggers
 * and hats as MotionEvent axes; both are mapped onto DEVICE_JOYn inputs. */
class InputHandler_Android: public InputHandler
{
public:
	InputHandler_Android();
	~InputHandler_Android();

	void Update();
	bool DevicesChanged();
	void GetDevicesAndDescriptions( std::vector<InputDeviceInfo> &vDevicesOut );
	InputDeviceState GetInputDeviceState( InputDevice id );
	RString GetDeviceSpecificInputString( const DeviceInput &di );
	wchar_t DeviceButtonToChar( DeviceButton button, bool bUseCurrentKeyModifiers );

	/* Whether a JOY device has Android's standard gamepad layout; InputMapper
	 * gives those a default mapping when no device-specific one matches. */
	static bool IsStandardGamepad( InputDevice id );

	/* Android's Back: the back gesture or button, a controller's back/view
	 * button, Quest's B/Y.  It's its own keyboard button (where unknown keys
	 * go, by keycode), so remapping Escape doesn't take it along, and
	 * InputMapper treats it as Back unless the user maps it to something. */
	static constexpr DeviceButton BACK_KEY = DeviceButton( KEY_OTHER_0 + AKEYCODE_BACK );

private:
	static bool OnInputEvent( const AInputEvent *pEvent );
	bool HandleKeyEvent( const AInputEvent *pEvent );
	bool HandleMotionEvent( const AInputEvent *pEvent );
	bool HandleJoystickMotion( const AInputEvent *pEvent, InputDevice dev );
	void HandleTouch( const AInputEvent *pEvent );

	void RefreshControllers();
	InputDevice GetControllerForDevice( int iDeviceId, bool bRegister );
	void SetButton( InputDevice dev, DeviceButton button, float fLevel, const RageTimer &now );

	// Current analog-derived button levels, so we only report changes.
	std::map<std::pair<InputDevice,DeviceButton>, bool> m_ButtonState;

	RageTimer m_LastControllerPoll;
	bool m_bDevicesChanged;
	bool m_bShift;
};

#endif

/*
 * (c) 2026 StepMania team
 * All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, and/or sell copies of the Software, and to permit persons to
 * whom the Software is furnished to do so, provided that the above
 * copyright notice(s) and this permission notice appear in all copies of
 * the Software and that both the above copyright notice(s) and this
 * permission notice appear in supporting documentation.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
 * THIRD PARTY RIGHTS. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS
 * INCLUDED IN THIS NOTICE BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT
 * OR CONSEQUENTIAL DAMAGES, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS
 * OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR
 * OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
 * PERFORMANCE OF THIS SOFTWARE.
 */
