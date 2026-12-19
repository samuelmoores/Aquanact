#import <AppKit/AppKit.h>

void SetMacApplicationIcon(const char* imagePath)
{
    @autoreleasepool
    {
        NSString* file = [NSString stringWithUTF8String:imagePath];
        NSImage* icon = [[NSImage alloc] initWithContentsOfFile:file];
        if (icon)
            [NSApp setApplicationIconImage:icon];
        [icon release];
    }
}
