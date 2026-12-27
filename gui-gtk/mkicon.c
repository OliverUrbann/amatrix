/* mkicon.c - build tool: writes the program's icon as a PNG for the desktop entry
 *     mkicon SIZE FILE.png
 */
#include <stdlib.h>
#include "icons.h"

int main(int argc, char **argv)
{
    return argc != 3 || cairo_surface_write_to_png(program_icon(atoi(argv[1]), 0), argv[2]) != CAIRO_STATUS_SUCCESS;
}
