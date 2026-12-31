#import <AppKit/AppKit.h>

#include <filesystem>

std::filesystem::path PickOutputDirectory(const std::filesystem::path& initialDirectory)
{
    @autoreleasepool
    {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        [panel setCanChooseFiles:NO];
        [panel setCanChooseDirectories:YES];
        [panel setAllowsMultipleSelection:NO];
        [panel setCanCreateDirectories:YES];
        [panel setTitle:@"Choose Game Output Folder"];
        [panel setPrompt:@"Choose Folder"];

        if (!initialDirectory.empty())
        {
            NSString* path = [NSString stringWithUTF8String:initialDirectory.c_str()];
            NSURL* url = [NSURL fileURLWithPath:path isDirectory:YES];
            [panel setDirectoryURL:url];
        }

        if ([panel runModal] != NSModalResponseOK || [panel URL] == nil)
            return {};

        const char* path = [[[panel URL] path] fileSystemRepresentation];
        return path ? std::filesystem::path(path) : std::filesystem::path{};
    }
}
