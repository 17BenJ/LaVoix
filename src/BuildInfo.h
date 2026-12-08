#pragma once

namespace buildInfo
{
/** A short code naming the exact sources this build was made from
    ("69cb308"), or "local" for a build made outside a git checkout.
    Shown in the window so a build can be told from the next one. */
const char* id() noexcept;

/** The version of the plugin ("0.3.0"), the one the host shows. */
const char* version() noexcept;
} // namespace buildInfo
