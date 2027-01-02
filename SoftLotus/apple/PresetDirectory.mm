#import <Foundation/Foundation.h>
#include "PresetPaths.h"

namespace softlotus::presets
{
fs::path root()
{
    @autoreleasepool
    {
        auto* files = NSFileManager.defaultManager;
        NSURL* container = [files containerURLForSecurityApplicationGroupIdentifier:@APP_GROUP_ID];
        // A local development build may lack a provisioned App Group.
        NSString* home = container ? container.path : NSHomeDirectory();
        return fs::path (home.fileSystemRepresentation) / "Library/Application Support/Soft Lotus/Presets";
    }
}
}
