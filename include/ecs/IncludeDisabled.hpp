#pragma once

namespace ecs
{
    // Query term. Rows that are disabled stay in the match. Not passed to `each`.
    struct IncludeDisabled
    {
    };
} // namespace ecs
