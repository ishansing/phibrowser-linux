# Agent brand images

The PNG files of fourteen of Mac's image sets, copied unchanged from
`phibrowser-mac` `Resources/Assets.xcassets/agents/` at `adb9b209`. Mac's file names are kept
(`<set>.png`, `<set>@2x.png`, `<set>@3x.png`: 18, 36 and 54 pixels square). Mac's
`Contents.json` files are not copied.

Mac's fifteenth set, `agent-generic`, is not copied: Mac cut it from an Apple
SF Symbol, and Apple's symbol files are not used on Linux.
Where Mac draws it, the page draws its own terminal glyph (`TerminalMark`).

They are template images: only the alpha channel is used, the colour comes
from where they are drawn. The ink spans 42 of the 54 pixels of each canvas
(Mac `AgentSpaceManager.swift:107-114`, `assetInkRatio`).

Mac's commit `3d8de8ac` says the seven newer marks were "rendered from
MIT-licensed monochrome marks (simple-icons, lobehub icons-static-svg)"
(Grok, Deep Code, Gemini CLI, GitHub Copilot, OpenCode, Qwen Code and
CodeBuddy; the Deep Code and Gemini CLI marks are not among these sets) and
that the earlier icons are hand-made. The same commit gives Antigravity "its
own mark" and names no source for it.

The page draws them through `agent-mark.css` as masks, choosing the 1x, 2x or
3x file by the display's density. `agent-phi` is not drawn on Linux (there is
no first-party agent), so no page asset embeds it.
