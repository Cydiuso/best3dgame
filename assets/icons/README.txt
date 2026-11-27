Icons of the editor (src/editor/ui/EditorIcons.cpp), drawn for this project.

Format: SVG on a 24 x 24 grid, outlines of width 2 with round ends - the same conventions as the icon sets Lucide,
Feather and Tabler, so a file from one of them can replace one here (mind its license). The reader
(src/editor/ui/SvgIcon.h) knows path, line, polyline, polygon, circle, ellipse and rect with the attributes fill, stroke
and stroke-width; no groups with their own style, no transforms, no gradients. The color of the file does not matter:
the editor tints the icon with the color of the theme.

The files are embedded into the program when building (CMakeLists.txt, EDITOR_ICONS). A new icon: file here, entry in
EDITOR_ICONS, in the enum Icon (EditorIcons.h) and in the table of EditorIcons.cpp.
