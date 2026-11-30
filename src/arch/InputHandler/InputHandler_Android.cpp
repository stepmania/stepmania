#include "global.h"
#include "InputHandler_Android.h"
#include "InputFilter.h"
#include "RageLog.h"
#include "RageUtil.h"
#include "archutils/Android/AndroidGlue.h"

#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <sys/system_properties.h>
#include <algorithm>
#include <cmath>
#include <string>

REGISTER_INPUT_HANDLER_CLASS( Android );

namespace
{
	const int NUM_CONTROLLER_SLOTS = DEVICE_JOY32 - DEVICE_JOY1 + 1;

	/* Controllers keep their DEVICE_JOYn slot for the life of the process,
	 * keyed by InputDevice descriptor, so unplugging and replugging a pad (or
	 * StepMania recreating its input handlers) doesn't reshuffle mappings. */
	struct ControllerSlot
	{
		int iDeviceId = -1;
		std::string sDescriptor;
		std::string sName;
		bool bConnected = false;
		bool bStandardGamepad = false;
	};
	ControllerSlot g_Slots[NUM_CONTROLLER_SLOTS];

	InputHandler_Android *g_pInstance = nullptr;

	/* Analog sticks need to be pushed past this to count as a press. */
	const float AXIS_THRESHOLD = 0.5f;

	RageTimer EventTime( std::int64_t iNanoseconds )
	{
		// Android event times are CLOCK_MONOTONIC, the same clock RageTimer uses.
		std::int64_t iMicros = iNanoseconds / 1000;
		return RageTimer( iMicros / 1000000, iMicros % 1000000 );
	}

	DeviceButton KeycodeToKeyboardButton( int32_t iKeyCode )
	{
		if( iKeyCode >= AKEYCODE_A && iKeyCode <= AKEYCODE_Z )
			return enum_add2( KEY_Ca, iKeyCode - AKEYCODE_A );
		if( iKeyCode >= AKEYCODE_0 && iKeyCode <= AKEYCODE_9 )
			return enum_add2( KEY_C0, iKeyCode - AKEYCODE_0 );
		if( iKeyCode >= AKEYCODE_F1 && iKeyCode <= AKEYCODE_F12 )
			return enum_add2( KEY_F1, iKeyCode - AKEYCODE_F1 );
		if( iKeyCode >= AKEYCODE_NUMPAD_0 && iKeyCode <= AKEYCODE_NUMPAD_9 )
			return enum_add2( KEY_KP_C0, iKeyCode - AKEYCODE_NUMPAD_0 );

		switch( iKeyCode )
		{
		case AKEYCODE_SPACE:		return KEY_SPACE;
		case AKEYCODE_APOSTROPHE:	return KEY_SQUOTE;
		case AKEYCODE_COMMA:		return KEY_COMMA;
		case AKEYCODE_MINUS:		return KEY_HYPHEN;
		case AKEYCODE_PERIOD:		return KEY_PERIOD;
		case AKEYCODE_SLASH:		return KEY_SLASH;
		case AKEYCODE_SEMICOLON:	return KEY_SEMICOLON;
		case AKEYCODE_EQUALS:		return KEY_EQUAL;
		case AKEYCODE_LEFT_BRACKET:	return KEY_LBRACKET;
		case AKEYCODE_BACKSLASH:	return KEY_BACKSLASH;
		case AKEYCODE_RIGHT_BRACKET:	return KEY_RBRACKET;
		case AKEYCODE_GRAVE:		return KEY_ACCENT;
		case AKEYCODE_AT:		return KEY_AT;
		case AKEYCODE_POUND:		return KEY_HASH;
		case AKEYCODE_STAR:		return KEY_ASTERISK;
		case AKEYCODE_PLUS:		return KEY_PLUS;
		case AKEYCODE_FORWARD_DEL:	return KEY_DEL;
		case AKEYCODE_DEL:		return KEY_BACK;	// Android's DEL is backspace
		case AKEYCODE_TAB:		return KEY_TAB;
		case AKEYCODE_ENTER:		return KEY_ENTER;
		case AKEYCODE_DPAD_CENTER:	return KEY_ENTER;
		case AKEYCODE_BREAK:		return KEY_PAUSE;
		case AKEYCODE_ESCAPE:		return KEY_ESC;
		case AKEYCODE_BACK:		return InputHandler_Android::BACK_KEY;
		case AKEYCODE_CTRL_LEFT:	return KEY_LCTRL;
		case AKEYCODE_CTRL_RIGHT:	return KEY_RCTRL;
		case AKEYCODE_SHIFT_LEFT:	return KEY_LSHIFT;
		case AKEYCODE_SHIFT_RIGHT:	return KEY_RSHIFT;
		case AKEYCODE_ALT_LEFT:		return KEY_LALT;
		case AKEYCODE_ALT_RIGHT:	return KEY_RALT;
		case AKEYCODE_META_LEFT:	return KEY_LMETA;
		case AKEYCODE_META_RIGHT:	return KEY_RMETA;
		case AKEYCODE_MENU:		return KEY_MENU;
		case AKEYCODE_FUNCTION:		return KEY_FN;
		case AKEYCODE_NUM_LOCK:		return KEY_NUMLOCK;
		case AKEYCODE_SCROLL_LOCK:	return KEY_SCRLLOCK;
		case AKEYCODE_CAPS_LOCK:	return KEY_CAPSLOCK;
		case AKEYCODE_SYSRQ:		return KEY_PRTSC;
		case AKEYCODE_DPAD_UP:		return KEY_UP;
		case AKEYCODE_DPAD_DOWN:	return KEY_DOWN;
		case AKEYCODE_DPAD_LEFT:	return KEY_LEFT;
		case AKEYCODE_DPAD_RIGHT:	return KEY_RIGHT;
		case AKEYCODE_INSERT:		return KEY_INSERT;
		case AKEYCODE_MOVE_HOME:	return KEY_HOME;
		case AKEYCODE_MOVE_END:		return KEY_END;
		case AKEYCODE_PAGE_UP:		return KEY_PGUP;
		case AKEYCODE_PAGE_DOWN:	return KEY_PGDN;
		case AKEYCODE_NUMPAD_DIVIDE:	return KEY_KP_SLASH;
		case AKEYCODE_NUMPAD_MULTIPLY:	return KEY_KP_ASTERISK;
		case AKEYCODE_NUMPAD_SUBTRACT:	return KEY_KP_HYPHEN;
		case AKEYCODE_NUMPAD_ADD:	return KEY_KP_PLUS;
		case AKEYCODE_NUMPAD_DOT:	return KEY_KP_PERIOD;
		case AKEYCODE_NUMPAD_EQUALS:	return KEY_KP_EQUAL;
		case AKEYCODE_NUMPAD_ENTER:	return KEY_KP_ENTER;
		default:			return DeviceButton_Invalid;
		}
	}

	/* Controller buttons.  The named gamepad buttons follow the order the
	 * Linux xpad/joydev drivers use, so mappings feel the same as on desktop.
	 * Generic HID controllers (most USB dance pads) report KEYCODE_BUTTON_1..16,
	 * which map straight across. */
	DeviceButton KeycodeToJoyButton( int32_t iKeyCode )
	{
		if( iKeyCode >= AKEYCODE_BUTTON_1 && iKeyCode <= AKEYCODE_BUTTON_16 )
			return enum_add2( JOY_BUTTON_1, iKeyCode - AKEYCODE_BUTTON_1 );

		switch( iKeyCode )
		{
		case AKEYCODE_BUTTON_A:		return JOY_BUTTON_1;
		case AKEYCODE_BUTTON_B:		return JOY_BUTTON_2;
		case AKEYCODE_BUTTON_X:		return JOY_BUTTON_3;
		case AKEYCODE_BUTTON_Y:		return JOY_BUTTON_4;
		case AKEYCODE_BUTTON_L1:	return JOY_BUTTON_5;
		case AKEYCODE_BUTTON_R1:	return JOY_BUTTON_6;
		case AKEYCODE_BUTTON_SELECT:	return JOY_BUTTON_7;
		case AKEYCODE_BUTTON_START:	return JOY_BUTTON_8;
		case AKEYCODE_BUTTON_MODE:	return JOY_BUTTON_9;
		case AKEYCODE_BUTTON_THUMBL:	return JOY_BUTTON_10;
		case AKEYCODE_BUTTON_THUMBR:	return JOY_BUTTON_11;
		case AKEYCODE_BUTTON_L2:	return JOY_BUTTON_12;
		case AKEYCODE_BUTTON_R2:	return JOY_BUTTON_13;
		case AKEYCODE_BUTTON_C:		return JOY_BUTTON_14;
		case AKEYCODE_BUTTON_Z:		return JOY_BUTTON_15;
		case AKEYCODE_DPAD_UP:		return JOY_HAT_UP;
		case AKEYCODE_DPAD_DOWN:	return JOY_HAT_DOWN;
		case AKEYCODE_DPAD_LEFT:	return JOY_HAT_LEFT;
		case AKEYCODE_DPAD_RIGHT:	return JOY_HAT_RIGHT;
		case AKEYCODE_DPAD_CENTER:	return JOY_BUTTON_1;
		default:			return DeviceButton_Invalid;
		}
	}

	bool IsControllerSource( int32_t iSource )
	{
		return (iSource & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD
			|| (iSource & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK;
	}

	/* An axis feeding a pair of opposed buttons (e.g. stick X -> left/right). */
	struct AxisMapping
	{
		int32_t iAxis;
		DeviceButton negative;
		DeviceButton positive;
	};
	const AxisMapping g_AxisMappings[] =
	{
		{ AMOTION_EVENT_AXIS_X,		JOY_LEFT,	JOY_RIGHT },
		{ AMOTION_EVENT_AXIS_Y,		JOY_UP,		JOY_DOWN },
		// Right stick: Android's standard gamepad layout puts it on Z/RZ.
		{ AMOTION_EVENT_AXIS_Z,		JOY_LEFT_2,	JOY_RIGHT_2 },
		{ AMOTION_EVENT_AXIS_RZ,	JOY_UP_2,	JOY_DOWN_2 },
		// Some controllers use RX/RY for the right stick instead.
		{ AMOTION_EVENT_AXIS_RX,	JOY_ROT_LEFT,	JOY_ROT_RIGHT },
		{ AMOTION_EVENT_AXIS_RY,	JOY_ROT_UP,	JOY_ROT_DOWN },
		{ AMOTION_EVENT_AXIS_HAT_X,	JOY_HAT_LEFT,	JOY_HAT_RIGHT },
		{ AMOTION_EVENT_AXIS_HAT_Y,	JOY_HAT_UP,	JOY_HAT_DOWN },
		// Analog triggers are 0..1, so only the positive half is used.
		{ AMOTION_EVENT_AXIS_LTRIGGER,	DeviceButton_Invalid,	JOY_AUX_1 },
		{ AMOTION_EVENT_AXIS_RTRIGGER,	DeviceButton_Invalid,	JOY_AUX_2 },
		{ AMOTION_EVENT_AXIS_BRAKE,	DeviceButton_Invalid,	JOY_AUX_3 },
		{ AMOTION_EVENT_AXIS_GAS,	DeviceButton_Invalid,	JOY_AUX_4 },
	};
}

InputHandler_Android::InputHandler_Android():
	m_bDevicesChanged(false), m_bShift(false)
{
	g_pInstance = this;
	RefreshControllers();	// drop controllers unplugged while no handler existed
	m_bDevicesChanged = false;
	AndroidGlue::SetInputCallback( OnInputEvent );
}

InputHandler_Android::~InputHandler_Android()
{
	AndroidGlue::SetInputCallback( nullptr );
	g_pInstance = nullptr;
}

void InputHandler_Android::Update()
{
	AndroidGlue::PumpEvents( false );

	/* Android has no cheap native hotplug callback, so poll the controller
	 * list for disconnects.  This is one small JNI call per second. */
	if( m_LastControllerPoll.Ago() > 1.0f )
	{
		m_LastControllerPoll.Touch();
		RefreshControllers();
	}

	InputHandler::UpdateTimer();
}

bool InputHandler_Android::DevicesChanged()
{
	return m_bDevicesChanged;
}

/* Controllers are registered when they're first used, not when Android
 * lists them.  Some listed "gamepads" never send gamepad input to a normal
 * app; on Meta Quest the Touch controllers are pointers whose B/Y buttons are
 * the system Back button.  Registering those up front would hand them player
 * slots (StepMania auto-maps the first two controllers to P1 and P2), leaving
 * a real gamepad unmapped.  This also means players get slots in the order
 * they first press something.
 *
 * Polling the list is still needed to notice disconnects. */
void InputHandler_Android::RefreshControllers()
{
	const std::vector<int> aiIds = AndroidGlue::GetGameControllerDeviceIds();
	for( int i = 0; i < NUM_CONTROLLER_SLOTS; ++i )
	{
		if( !g_Slots[i].bConnected )
			continue;
		if( std::find(aiIds.begin(), aiIds.end(), g_Slots[i].iDeviceId) != aiIds.end() )
			continue;
		g_Slots[i].bConnected = false;
		m_bDevicesChanged = true;
		if( LOG )
			LOG->Info( "Android controller disconnected: \"%s\" (Joy%d)", g_Slots[i].sName.c_str(), i + 1 );
	}
}

InputDevice InputHandler_Android::GetControllerForDevice( int iDeviceId, bool bRegister )
{
	for( int i = 0; i < NUM_CONTROLLER_SLOTS; ++i )
		if( g_Slots[i].bConnected && g_Slots[i].iDeviceId == iDeviceId )
			return enum_add2( DEVICE_JOY1, i );

	// Negative IDs are virtual devices (e.g. injected events), not controllers.
	if( !bRegister || iDeviceId < 0 )
		return InputDevice_Invalid;

	const std::string sDescriptor = AndroidGlue::GetInputDeviceDescriptor( iDeviceId );
	const std::string sName = AndroidGlue::GetInputDeviceName( iDeviceId );

	// Prefer the slot this controller had before; else the first slot never
	// used; else any disconnected slot.
	int iSlot = -1;
	for( int i = 0; i < NUM_CONTROLLER_SLOTS && iSlot == -1; ++i )
		if( !g_Slots[i].bConnected && !sDescriptor.empty() && g_Slots[i].sDescriptor == sDescriptor )
			iSlot = i;
	for( int i = 0; i < NUM_CONTROLLER_SLOTS && iSlot == -1; ++i )
		if( g_Slots[i].sDescriptor.empty() && !g_Slots[i].bConnected )
			iSlot = i;
	for( int i = 0; i < NUM_CONTROLLER_SLOTS && iSlot == -1; ++i )
		if( !g_Slots[i].bConnected )
			iSlot = i;
	if( iSlot == -1 )
		return InputDevice_Invalid;	// more than 32 controllers

	ControllerSlot &slot = g_Slots[iSlot];
	slot.iDeviceId = iDeviceId;
	slot.sDescriptor = sDescriptor;
	slot.sName = sName.empty() ? "Game controller" : sName;
	slot.bConnected = true;
	slot.bStandardGamepad = AndroidGlue::IsStandardGamepad( iDeviceId );
	m_bDevicesChanged = true;
	if( LOG )
		LOG->Info( "Android controller connected as Joy%d: \"%s\" (id %d, %s, %s)", iSlot + 1,
			slot.sName.c_str(), iDeviceId, AndroidGlue::DescribeInputDevice(iDeviceId).c_str(),
			slot.bStandardGamepad ? "standard gamepad layout" : "generic joystick" );
	return enum_add2( DEVICE_JOY1, iSlot );
}

void InputHandler_Android::GetDevicesAndDescriptions( std::vector<InputDeviceInfo> &vDevicesOut )
{
	vDevicesOut.push_back( InputDeviceInfo(DEVICE_KEYBOARD, "Keyboard") );
	vDevicesOut.push_back( InputDeviceInfo(DEVICE_MOUSE, "Touchscreen") );
	for( int i = 0; i < NUM_CONTROLLER_SLOTS; ++i )
		if( g_Slots[i].bConnected )
			vDevicesOut.push_back( InputDeviceInfo(enum_add2(DEVICE_JOY1, i), g_Slots[i].sName) );
	m_bDevicesChanged = false;
}

bool InputHandler_Android::IsStandardGamepad( InputDevice id )
{
	if( id < DEVICE_JOY1 || id > DEVICE_JOY32 )
		return false;
	const ControllerSlot &slot = g_Slots[id - DEVICE_JOY1];
	return slot.bConnected && slot.bStandardGamepad;
}

InputDeviceState InputHandler_Android::GetInputDeviceState( InputDevice id )
{
	if( id >= DEVICE_JOY1 && id <= DEVICE_JOY32 )
	{
		const ControllerSlot &slot = g_Slots[id - DEVICE_JOY1];
		if( slot.bConnected )
			return InputDeviceState_Connected;
		return slot.sDescriptor.empty() ? InputDeviceState_NoInputHandler : InputDeviceState_Unplugged;
	}
	return InputDeviceState_Connected;
}

RString InputHandler_Android::GetDeviceSpecificInputString( const DeviceInput &di )
{
	if( di.device == DEVICE_KEYBOARD && di.button == BACK_KEY )
		return "Android Back";
	if( di.device >= DEVICE_JOY1 && di.device <= DEVICE_JOY32 )
	{
		/* Name buttons the way Android (and the controller) labels them. */
		switch( di.button )
		{
		case JOY_BUTTON_1:	return "A";
		case JOY_BUTTON_2:	return "B";
		case JOY_BUTTON_3:	return "X";
		case JOY_BUTTON_4:	return "Y";
		case JOY_BUTTON_5:	return "L1";
		case JOY_BUTTON_6:	return "R1";
		case JOY_BUTTON_7:	return "Select";
		case JOY_BUTTON_8:	return "Start";
		case JOY_BUTTON_9:	return "Mode";
		case JOY_BUTTON_10:	return "L3";
		case JOY_BUTTON_11:	return "R3";
		case JOY_BUTTON_12:	return "L2";
		case JOY_BUTTON_13:	return "R2";
		case JOY_AUX_1:		return "L2 (analog)";
		case JOY_AUX_2:		return "R2 (analog)";
		default:		break;
		}
	}
	return InputHandler::GetDeviceSpecificInputString( di );
}

wchar_t InputHandler_Android::DeviceButtonToChar( DeviceButton button, bool bUseCurrentKeyModifiers )
{
	return InputHandler::DeviceButtonToChar( button, bUseCurrentKeyModifiers );
}

void InputHandler_Android::SetButton( InputDevice dev, DeviceButton button, float fLevel, const RageTimer &now )
{
	if( button == DeviceButton_Invalid )
		return;
	const bool bDown = fLevel > AXIS_THRESHOLD;
	bool &bState = m_ButtonState[std::make_pair(dev, button)];
	if( bState == bDown )
		return;
	bState = bDown;
	ButtonPressed( DeviceInput(dev, button, bDown ? 1.0f : 0.0f, now) );
}

/* `adb shell setprop debug.stepmania.input 1` (then restart the game) logs
 * every input event to logcat under the tag StepManiaInput: handy for seeing
 * what an unfamiliar controller actually sends. */
static bool InputLoggingEnabled()
{
	static int s_iEnabled = -1;
	if( s_iEnabled == -1 )
	{
		char buf[PROP_VALUE_MAX] = "";
		__system_property_get( "debug.stepmania.input", buf );
		s_iEnabled = buf[0] == '1';
	}
	return s_iEnabled == 1;
}

static void LogInputEvent( const AInputEvent *pEvent )
{
	const int32_t iSource = AInputEvent_getSource( pEvent );
	const int32_t iDevice = AInputEvent_getDeviceId( pEvent );
	if( AInputEvent_getType(pEvent) == AINPUT_EVENT_TYPE_KEY )
	{
		__android_log_print( ANDROID_LOG_INFO, "StepManiaInput", "key dev=%d source=0x%x keycode=%d action=%d repeat=%d",
			iDevice, iSource, AKeyEvent_getKeyCode(pEvent), AKeyEvent_getAction(pEvent), AKeyEvent_getRepeatCount(pEvent) );
		return;
	}
	const int32_t aiAxes[] = { AMOTION_EVENT_AXIS_X, AMOTION_EVENT_AXIS_Y, AMOTION_EVENT_AXIS_Z, AMOTION_EVENT_AXIS_RZ,
		AMOTION_EVENT_AXIS_RX, AMOTION_EVENT_AXIS_RY, AMOTION_EVENT_AXIS_HAT_X, AMOTION_EVENT_AXIS_HAT_Y,
		AMOTION_EVENT_AXIS_LTRIGGER, AMOTION_EVENT_AXIS_RTRIGGER, AMOTION_EVENT_AXIS_VSCROLL, AMOTION_EVENT_AXIS_HSCROLL };
	const char *const aszAxes[] = { "X", "Y", "Z", "RZ", "RX", "RY", "HATX", "HATY", "LT", "RT", "VSCROLL", "HSCROLL" };
	std::string sAxes;
	for( unsigned i = 0; i < sizeof(aiAxes)/sizeof(aiAxes[0]); ++i )
	{
		const float f = AMotionEvent_getAxisValue( pEvent, aiAxes[i], 0 );
		if( f != 0 )
			sAxes += ssprintf( " %s=%.2f", aszAxes[i], f );
	}
	__android_log_print( ANDROID_LOG_INFO, "StepManiaInput", "motion dev=%d source=0x%x action=%d buttons=0x%x%s",
		iDevice, iSource, AMotionEvent_getAction(pEvent), AMotionEvent_getButtonState(pEvent), sAxes.c_str() );
}

bool InputHandler_Android::OnInputEvent( const AInputEvent *pEvent )
{
	if( InputLoggingEnabled() )
		LogInputEvent( pEvent );
	if( g_pInstance == nullptr )
		return false;
	switch( AInputEvent_getType(pEvent) )
	{
	case AINPUT_EVENT_TYPE_KEY:	return g_pInstance->HandleKeyEvent( pEvent );
	case AINPUT_EVENT_TYPE_MOTION:	return g_pInstance->HandleMotionEvent( pEvent );
	default:			return false;
	}
}

bool InputHandler_Android::HandleKeyEvent( const AInputEvent *pEvent )
{
	const int32_t iKeyCode = AKeyEvent_getKeyCode( pEvent );
	const int32_t iAction = AKeyEvent_getAction( pEvent );
	const int32_t iSource = AInputEvent_getSource( pEvent );

	// Let the system have volume and media keys.
	switch( iKeyCode )
	{
	case AKEYCODE_VOLUME_UP:
	case AKEYCODE_VOLUME_DOWN:
	case AKEYCODE_VOLUME_MUTE:
	case AKEYCODE_POWER:
	case AKEYCODE_HOME:
	case AKEYCODE_APP_SWITCH:
		return false;
	default:
		break;
	}

	// Key repeat is synthesized by InputFilter; ignore Android's.
	if( iAction == AKEY_EVENT_ACTION_DOWN && AKeyEvent_getRepeatCount(pEvent) > 0 )
		return true;
	if( iAction != AKEY_EVENT_ACTION_DOWN && iAction != AKEY_EVENT_ACTION_UP )
		return true;

	const bool bDown = iAction == AKEY_EVENT_ACTION_DOWN;
	const RageTimer now = EventTime( AKeyEvent_getEventTime(pEvent) );

	if( iKeyCode == AKEYCODE_SHIFT_LEFT || iKeyCode == AKEYCODE_SHIFT_RIGHT )
		m_bShift = bDown;

	/* Buttons from a controller go to that controller's JOY device.  BACK is
	 * the exception: pads send it for their "back"/"view" button and it
	 * should always mean "go back". */
	if( IsControllerSource(iSource) && iKeyCode != AKEYCODE_BACK )
	{
		DeviceButton button = KeycodeToJoyButton( iKeyCode );
		InputDevice dev = button != DeviceButton_Invalid
			? GetControllerForDevice( AInputEvent_getDeviceId(pEvent), bDown ) : InputDevice_Invalid;
		if( button != DeviceButton_Invalid && dev != InputDevice_Invalid )
		{
			ButtonPressed( DeviceInput(dev, button, bDown ? 1.0f : 0.0f, now) );
			return true;
		}
	}

	DeviceButton button = KeycodeToKeyboardButton( iKeyCode );
	if( button == DeviceButton_Invalid )
	{
		// Unknown keys still get a stable keyboard button so they can be mapped.
		if( iKeyCode <= 0 || iKeyCode > KEY_LAST_OTHER - KEY_OTHER_0 )
			return false;
		button = enum_add2( KEY_OTHER_0, iKeyCode );
	}
	ButtonPressed( DeviceInput(DEVICE_KEYBOARD, button, bDown ? 1.0f : 0.0f, now) );
	return true;
}

bool InputHandler_Android::HandleMotionEvent( const AInputEvent *pEvent )
{
	const int32_t iSource = AInputEvent_getSource( pEvent );

	if( (iSource & AINPUT_SOURCE_CLASS_JOYSTICK) && IsControllerSource(iSource) )
	{
		// Analog noise from an idle stick shouldn't register a controller.
		bool bDecisive = false;
		for( const AxisMapping &m : g_AxisMappings )
			if( std::abs(AMotionEvent_getAxisValue(pEvent, m.iAxis, 0)) > AXIS_THRESHOLD )
				bDecisive = true;
		InputDevice dev = GetControllerForDevice( AInputEvent_getDeviceId(pEvent), bDecisive );
		if( dev == InputDevice_Invalid )
			return bDecisive ? false : true;
		return HandleJoystickMotion( pEvent, dev );
	}

	if( iSource & AINPUT_SOURCE_CLASS_POINTER )
	{
		HandleTouch( pEvent );
		return true;
	}

	return false;
}

bool InputHandler_Android::HandleJoystickMotion( const AInputEvent *pEvent, InputDevice dev )
{
	const RageTimer now = EventTime( AMotionEvent_getEventTime(pEvent) );
	for( const AxisMapping &m : g_AxisMappings )
	{
		const float fValue = AMotionEvent_getAxisValue( pEvent, m.iAxis, 0 );
		SetButton( dev, m.negative, std::max(-fValue, 0.0f), now );
		SetButton( dev, m.positive, std::max(fValue, 0.0f), now );
	}
	return true;
}

void InputHandler_Android::HandleTouch( const AInputEvent *pEvent )
{
	/* The primary pointer acts as a mouse with the left button held while
	 * touching.  Coordinates are converted into pixels of the game area,
	 * which is what the desktop handlers report.  Window pixels are physical
	 * pixels, so screen density doesn't need separate handling. */
	const int32_t iAction = AMotionEvent_getAction( pEvent ) & AMOTION_EVENT_ACTION_MASK;
	const RageTimer now = EventTime( AMotionEvent_getEventTime(pEvent) );

	const AndroidGlue::WindowSizes sizes = AndroidGlue::GetWindowSizes();
	float fX = AMotionEvent_getX( pEvent, 0 );
	float fY = AMotionEvent_getY( pEvent, 0 );
	if( sizes.iNativeWidth > 0 && sizes.iNativeHeight > 0 )
	{
		// Window pixels -> buffer pixels -> game area (minus any letterbox).
		fX = fX * sizes.iBufferWidth / sizes.iNativeWidth - (sizes.iBufferWidth - sizes.iContentWidth) / 2.0f;
		fY = fY * sizes.iBufferHeight / sizes.iNativeHeight - (sizes.iBufferHeight - sizes.iContentHeight) / 2.0f;
	}
	if( INPUTFILTER )
		INPUTFILTER->UpdateCursorLocation( fX, fY );

	switch( iAction )
	{
	case AMOTION_EVENT_ACTION_DOWN:
		ButtonPressed( DeviceInput(DEVICE_MOUSE, MOUSE_LEFT, 1.0f, now) );
		break;
	case AMOTION_EVENT_ACTION_UP:
	case AMOTION_EVENT_ACTION_CANCEL:
		ButtonPressed( DeviceInput(DEVICE_MOUSE, MOUSE_LEFT, 0.0f, now) );
		break;
	default:
		break;
	}
}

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
