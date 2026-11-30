#ifndef ANDROID_GLUE_H
#define ANDROID_GLUE_H

/* Shared state between android_main and the Android arch drivers.
 *
 * The game runs on the native_app_glue thread ("Main thread").  Lifecycle and
 * input events arrive on that thread's looper and are drained by PumpEvents(),
 * which the window and input drivers call once per frame.  Drivers register
 * callbacks here instead of talking to android_app directly. */

#include <jni.h>
#include <string>
#include <vector>

struct android_app;
struct AInputEvent;
struct ANativeWindow;

namespace AndroidGlue
{
	void Init( android_app *pApp );
	android_app *GetApp();

	/* Drain pending lifecycle/input events.  If bBlockWhileNoWindow is set and
	 * the app has no window (backgrounded), block until it gets one back or
	 * the app is being destroyed. */
	void PumpEvents( bool bBlockWhileNoWindow );

	ANativeWindow *GetWindow();

	/* The window's size on screen (touch coordinates are in this space), the
	 * size of the buffer we render to, and the size of the game area centered
	 * in that buffer (smaller if letterboxed). */
	struct WindowSizes
	{
		int iNativeWidth = 0, iNativeHeight = 0;
		int iBufferWidth = 0, iBufferHeight = 0;
		int iContentWidth = 0, iContentHeight = 0;
	};
	void SetWindowSizes( int iNativeWidth, int iNativeHeight, int iBufferWidth, int iBufferHeight,
		int iContentWidth, int iContentHeight );
	WindowSizes GetWindowSizes();

	/* The window's width/height, or 0 if there's no window. */
	float GetWindowAspectRatio();
	bool IsDestroyRequested();

	/* Wait for the first window, pumping events.  Returns false if the app is
	 * destroyed first. */
	bool WaitForWindow();

	/* Return true if the event was consumed. */
	typedef bool (*InputCallback)( const AInputEvent *pEvent );
	void SetInputCallback( InputCallback cb );

	/* Called on the main thread.  OnWindowDestroyed must release any EGL
	 * surface for the window before returning. */
	struct WindowListener
	{
		virtual ~WindowListener() { }
		virtual void OnWindowCreated( ANativeWindow *pWindow ) = 0;
		virtual void OnWindowDestroyed() = 0;
		virtual void OnWindowResized() { }
	};
	void SetWindowListener( WindowListener *pListener );

	/* The sound driver pauses its stream while the app is in the background. */
	typedef void (*PauseCallback)( bool bPaused );
	void SetPauseCallback( PauseCallback cb );

	/* JNI.  The env is attached on first use for the calling thread. */
	JNIEnv *GetEnv();
	JavaVM *GetJavaVM();
	jobject GetActivity();

	/* Call a no-argument String method on the activity. */
	std::string CallActivityStringMethod( const char *szMethod );
	bool CallActivityBoolMethod( const char *szMethod );

	/* Paths prepared by the Java launcher. */
	std::string GetApkPath();	// the base APK; game data is under assets/
	std::string GetUserDataPath();	// writable, user visible (/sdcard/StepMania)

	/* Input device queries, answered by android.view.InputDevice. */
	std::vector<int> GetGameControllerDeviceIds();
	std::string GetInputDeviceName( int iDeviceId );
	std::string GetInputDeviceDescriptor( int iDeviceId );
	bool IsStandardGamepad( int iDeviceId );
	std::string DescribeInputDevice( int iDeviceId );	// vendor/product/sources, for logs

	/* The Java loading screen shown over the game window until the
	 * renderer draws: a status line, and progress (iTotal <= 0: unknown). */
	void SetLoadingStatus( const std::string &sText, int iProgress, int iTotal );
	void HideLoadingScreen();

	bool OpenURL( const std::string &sUrl );
	std::string GetClipboardText();
	std::string GetPreferredLanguage();

	/* Ask the activity to finish; the process exits once android_main returns. */
	void Finish();
}

#endif
