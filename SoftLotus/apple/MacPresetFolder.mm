#include "../UserPresetFolder.h"
#include "UserFolderBookmark.h"
#import <Foundation/Foundation.h>

namespace softlotus::presets
{
namespace
{
std::string bookmark (NSURL* url)
{
    NSData* data = [url bookmarkDataWithOptions:NSURLBookmarkCreationWithSecurityScope
                 includingResourceValuesForKeys:nil relativeToURL:nil error:nullptr];
    if (!data.length) throw std::runtime_error ("Cannot remember access to this user preset folder.");
    return { static_cast<const char*> (data.bytes), data.length };
}
}

class MacPresetAccess
{
public:
    explicit MacPresetAccess (const std::string& bytes)
    {
        NSData* data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
        url = [NSURL URLByResolvingBookmarkData:data
                    options:NSURLBookmarkResolutionWithSecurityScope | NSURLBookmarkResolutionWithoutUI |
                            NSURLBookmarkResolutionWithoutMounting
                    relativeToURL:nil bookmarkDataIsStale:&stale error:nullptr];
        if (![url startAccessingSecurityScopedResource]) throw std::runtime_error (reselectUserFolder);
    }

    MacPresetAccess (const MacPresetAccess&) = delete;
    MacPresetAccess& operator= (const MacPresetAccess&) = delete;
    ~MacPresetAccess() { [url stopAccessingSecurityScopedResource]; }

    fs::path directory() const
    {
        const auto* path = url.fileSystemRepresentation;
        if (!path) throw std::runtime_error (reselectUserFolder);
        return userDirectory (path);
    }

    NSURL* url;
    BOOL stale = NO;
};

UserFolder macUserFolder (const fs::path& root)
{
    @autoreleasepool
    {
        const UserFolderBookmark setting (root);
        return setting.open ([&] (const std::string& bytes) -> UserFolder {
            auto access = std::make_shared<MacPresetAccess> (bytes);
            const auto directory = access->directory();
            if (access->stale) setting.save (bookmark (access->url), bytes);
            return { directory, std::move (access) };
        });
    }
}

fs::path chooseUserFolder (const fs::path& root, const fs::path& selected)
{
    @autoreleasepool
    {
        const auto path = selectedUserDirectory (selected);
        const UserFolderBookmark setting (root);
        if (setting.selectLocal (path)) return root / "User";
        NSURL* url = [NSURL fileURLWithFileSystemRepresentation:path.c_str() isDirectory:YES relativeToURL:nil];
        const auto bytes = bookmark (url);
        // Check the resolved grant before replacing a working choice.
        const MacPresetAccess access (bytes);
        const auto directory = access.directory();
        setting.saveVerified (directory, bytes);
        return directory;
    }
}

void forgetUserFolder (const fs::path& root)
{
    UserFolderBookmark (root).reset();
}
}
