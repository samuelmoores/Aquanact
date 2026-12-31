#import <AppKit/AppKit.h>

void SetMacApplicationIcon(const char* imagePath)
{
    @autoreleasepool
    {
        NSString* file = [NSString stringWithUTF8String:imagePath];
        NSImage* icon = [[NSImage alloc] initWithContentsOfFile:file];
        if (icon)
        {
            // Leave some transparent space around the artwork so it sits at a
            // similar visual size to other icons in the macOS Dock.
            const NSSize canvasSize = [icon size];
            const CGFloat artworkScale = 0.78;
            const NSSize artworkSize = NSMakeSize(canvasSize.width * artworkScale,
                                                   canvasSize.height * artworkScale);
            const NSRect artworkRect = NSMakeRect((canvasSize.width - artworkSize.width) / 2.0,
                                                  (canvasSize.height - artworkSize.height) / 2.0,
                                                  artworkSize.width,
                                                  artworkSize.height);
            NSImage* dockIcon = [[NSImage alloc] initWithSize:canvasSize];
            [dockIcon lockFocus];
            [icon drawInRect:artworkRect
                    fromRect:NSZeroRect
                   operation:NSCompositingOperationCopy
                    fraction:1.0];
            [dockIcon unlockFocus];
            [NSApp setApplicationIconImage:dockIcon];
            [dockIcon release];
        }
        [icon release];
    }
}
