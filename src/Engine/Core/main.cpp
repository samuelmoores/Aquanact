#include <Engine/Core/Root.h>
#include <Engine/Core/BootLog.h>

#include <exception>

#if defined(AQUANACT_GAME) && !defined(AQUANACT_WEB) && defined(_WIN32)
#include <Windows.h>
#endif

static int RunApplication(int argc, char** argv)
{
	BootLog::Initialize(argc > 0 ? argv[0] : nullptr);
#ifdef __EMSCRIPTEN__
	Root* webRoot = nullptr;
#endif
	try
	{
		BootLog::SetStage("Root construction");
#ifdef __EMSCRIPTEN__
		// Emscripten schedules the frame callback and returns to the browser event
		// loop. Keep Root alive for that callback instead of running native cleanup.
		webRoot = new Root();
		webRoot->startUp(argc, argv);
		BootLog::SetStage("application running");
#else
		Root root;
		root.startUp(argc, argv);
		BootLog::SetStage("application running");
		root.run();
		BootLog::SetStage("application shutdown");
		root.shutDown();
		BootLog::SetStage("shutdown complete");
		return 0;
#endif
	}
	catch (const std::exception& exception)
	{
		BootLog::WriteException("unhandled std::exception", exception.what());
#ifdef __EMSCRIPTEN__
		BootLog::SetDisplayCallback({});
		if (webRoot)
		{
			webRoot->shutDown();
			delete webRoot;
		}
#endif
		return 1;
	}
	catch (...)
	{
		BootLog::WriteException("unhandled non-standard exception", "unknown exception");
#ifdef __EMSCRIPTEN__
		BootLog::SetDisplayCallback({});
		if (webRoot)
		{
			webRoot->shutDown();
			delete webRoot;
		}
#endif
		return 1;
	}

#ifdef __EMSCRIPTEN__
	// emscripten_set_main_loop_arg(..., true) unwinds with a special control
	// exception. Keep it outside these startup catches so it is not mistaken
	// for an application failure and followed by a shutdown.
	webRoot->run();
	return 0;
#endif
}

#if defined(AQUANACT_GAME) && !defined(AQUANACT_WEB) && defined(_WIN32)
int APIENTRY WinMain(HINSTANCE, HINSTANCE, LPSTR, int) 
{
    return RunApplication(__argc, __argv);
}
#else
int main(int argc, char** argv)
{
    return RunApplication(argc, argv);
}
#endif


