#include "Engine/Core/Window.h"
#include <stdexcept>
#include <iostream>
#include <algorithm>

#if defined(__APPLE__) || (defined(AQUANACT_GAME) && !defined(_WIN32) && !defined(__EMSCRIPTEN__))
#include "Engine/Core/FileSystem.h"
#endif

#if defined(__APPLE__)
void SetMacApplicationIcon(const char* imagePath);
#elif defined(AQUANACT_GAME) && !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include "Engine/Core/StbImage.h"
#endif

void Window::startUp(const char* title)
{
    glfwSetErrorCallback([](int errorCode, const char* description)
    {
        std::cerr << "GLFW error " << errorCode << ": "
            << (description ? description : "unknown error") << std::endl;
    });

    /* Initialize the library */
    if (!glfwInit())
        throw std::runtime_error("Failed to initialize GLFW");

    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);

#if defined(__APPLE__)
    // macOS supports OpenGL only through a forward-compatible core profile;
    // its highest supported version is 4.1.
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#else
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_COMPAT_PROFILE);
#endif
    glfwWindowHint(GLFW_STENCIL_BITS, 8);
    glfwWindowHint(GLFW_SAMPLES, 4);

    /* Create a normal window first. It is changed to borderless fullscreen
       after the context exists, avoiding exclusive display mode switching. */
    m_glfwWindow = glfwCreateWindow(m_windowedWidth, m_windowedHeight,
        title, NULL, NULL);
    if (!m_glfwWindow)
    {
        glfwTerminate();
        throw std::runtime_error("Failed to create GLFW window");
    }

#ifdef __EMSCRIPTEN__
    // GLFW's browser backend updates the tab title through this setter.
    glfwSetWindowTitle(m_glfwWindow, title);
#endif

#if defined(__APPLE__)
    const auto executableDirectory = FileSystem().ExecutableDirectory();
    auto iconPath = executableDirectory / "resources" / "bootImage" / "aquanact_app_icon_full.png";
#ifdef AQUANACT_GAME
    if (const auto selectedIcon = executableDirectory / "game-icon.png"; std::filesystem::is_regular_file(selectedIcon))
        iconPath = selectedIcon;
#endif
    SetMacApplicationIcon(iconPath.c_str());
#elif defined(AQUANACT_GAME) && !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    const auto directory = FileSystem().ExecutableDirectory();
    auto iconPath = directory / "game-icon.png";
    if (!std::filesystem::is_regular_file(iconPath))
        iconPath = directory / "resources" / "bootImage" / "aquanact_app_icon_full.png";
    try
    {
        StbImage image;
        image.loadFromFile(iconPath.string());
        GLFWimage icon{image.getWidth(), image.getHeight(), image.getData()};
        glfwSetWindowIcon(m_glfwWindow, 1, &icon);
    }
    catch (const std::exception& error)
    {
        std::cerr << "Could not set the game icon: " << error.what() << '\n';
    }
#endif

    /* Make the window's context current */
    glfwMakeContextCurrent(m_glfwWindow);
    // Frame pacing is controlled by Root rather than the display compositor.
    // This keeps Present from blocking at an unexpected refresh interval.
#ifndef __EMSCRIPTEN__
    glfwSwapInterval(0);
#endif
}

void Window::shutDown()
{
    if (m_glfwWindow) {
        glfwDestroyWindow(m_glfwWindow);
        m_glfwWindow = nullptr;
    }
    glfwTerminate();
}

void Window::GetFramebufferSize(int& width, int& height) const
{
    width = 0;
    height = 0;
    if (!m_glfwWindow)
    {
        return;
    }

    glfwGetFramebufferSize(m_glfwWindow, &width, &height);
}

void Window::GetWindowSize(int& width, int& height) const
{
    width = 0;
    height = 0;
    if (m_glfwWindow)
        glfwGetWindowSize(m_glfwWindow, &width, &height);
}

bool Window::ShouldClose() const
{
	if (!m_glfwWindow)
		return true;
	if (m_closeConfirmed)
		return true;
	if (!glfwWindowShouldClose(m_glfwWindow))
		return false;
#ifdef AQUANACT_GAME
	return true;
#else
	m_closeRequested = true;
	glfwSetWindowShouldClose(m_glfwWindow, GLFW_FALSE);
	return false;
#endif
}

void Window::ConfirmClose()
{
	m_closeRequested = false;
	m_closeConfirmed = true;
	if (m_glfwWindow)
		glfwSetWindowShouldClose(m_glfwWindow, GLFW_TRUE);
}

void Window::CancelClose()
{
	m_closeRequested = false;
	m_closeConfirmed = false;
	if (m_glfwWindow)
		glfwSetWindowShouldClose(m_glfwWindow, GLFW_FALSE);
}

void Window::SwapBuffers()
{
    glfwSwapBuffers(m_glfwWindow);
}

void Window::PollEvents()
{
    glfwPollEvents();
}

void Window::Focus()
{
	if (m_glfwWindow)
	{
		glfwFocusWindow(m_glfwWindow);
	}
}

void Window::ToggleFullscreen()
{
	if (!m_glfwWindow) return;

	if (!m_fullscreen)
	{
		glfwGetWindowPos(m_glfwWindow, &m_windowedX, &m_windowedY);
		glfwGetWindowSize(m_glfwWindow, &m_windowedWidth, &m_windowedHeight);
		GLFWmonitor* monitor = glfwGetPrimaryMonitor();
		const GLFWvidmode* mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
		if (!mode) return;
		int monitorX = 0;
		int monitorY = 0;
		glfwGetMonitorPos(monitor, &monitorX, &monitorY);
		glfwSetWindowAttrib(m_glfwWindow, GLFW_DECORATED, GLFW_FALSE);
		glfwSetWindowMonitor(m_glfwWindow, nullptr, monitorX, monitorY, mode->width, mode->height, 0);
		m_fullscreen = true;
	}
	else
	{
		glfwSetWindowAttrib(m_glfwWindow, GLFW_DECORATED, GLFW_TRUE);
		glfwSetWindowMonitor(m_glfwWindow, nullptr, m_windowedX, m_windowedY,
			m_windowedWidth, m_windowedHeight, 0);
		m_fullscreen = false;
	}
}

double Window::RefreshRate() const
{
	if (!m_glfwWindow)
	{
		return 60.0;
	}

	int monitorCount = 0;
	GLFWmonitor** monitors = glfwGetMonitors(&monitorCount);
	int windowX = 0, windowY = 0, windowWidth = 0, windowHeight = 0;
	glfwGetWindowPos(m_glfwWindow, &windowX, &windowY);
	glfwGetWindowSize(m_glfwWindow, &windowWidth, &windowHeight);

	GLFWmonitor* activeMonitor = glfwGetPrimaryMonitor();
	int largestOverlap = -1;
	for (int index = 0; monitors && index < monitorCount; ++index)
	{
		int monitorX = 0, monitorY = 0;
		glfwGetMonitorPos(monitors[index], &monitorX, &monitorY);
		const GLFWvidmode* mode = glfwGetVideoMode(monitors[index]);
		if (!mode) continue;
		const int overlapWidth = std::max(0, std::min(windowX + windowWidth, monitorX + mode->width) - std::max(windowX, monitorX));
		const int overlapHeight = std::max(0, std::min(windowY + windowHeight, monitorY + mode->height) - std::max(windowY, monitorY));
		const int overlap = overlapWidth * overlapHeight;
		if (overlap > largestOverlap) { largestOverlap = overlap; activeMonitor = monitors[index]; }
	}

	const GLFWvidmode* mode = activeMonitor ? glfwGetVideoMode(activeMonitor) : nullptr;
	return mode && mode->refreshRate > 0 ? static_cast<double>(mode->refreshRate) : 60.0;
}

Window::~Window()
{
    shutDown();
}

