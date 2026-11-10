"""Use flash-backed tables in the GFX data-bus translation unit only."""
from pathlib import Path
import runpy
Import('env')

project = Path(env.subst('$PROJECT_DIR')).resolve()
repository = next((path for path in (project, *project.parents)
                   if (path / 'tools/gfx_flash_tables.py').is_file() and
                      (path / 'include/display/ProgmemTable.h').is_file()), None)
if repository is None:
    raise RuntimeError('GFX flash-table adapter repository root not found')
env['SMALLTV_REPOSITORY_ROOT'] = str(repository)
generate = runpy.run_path(str(repository / 'tools/gfx_flash_tables.py'))['generate']


def adapt_tables(build_env, node):
    source = Path(node.srcnode().get_abspath())
    if source.name != 'Arduino_DataBus.cpp' or source.parent.parent.name != 'GFX Library for Arduino':
        return node
    output = (Path(build_env.subst('$PROJECT_BUILD_DIR')) / build_env.subst('$PIOENV') / 'gfx-flash').resolve()
    if not output.is_relative_to(repository):
        raise RuntimeError('Generated GFX headers must stay inside this repository')
    header = generate(source.parent, output)
    scoped = build_env.Clone()
    scoped.Append(CXXFLAGS=['-include', scoped.File(str(header))])
    print('[gfx_flash_tables] Using flash-backed GFX 1.6.9 color tables')
    compiled = scoped.Object(node)[0]
    # SCons's source scanner sees the upstream include. The forced replacement
    # and its accessor must also invalidate this object on incremental builds.
    scoped.Depends(compiled, [str(header), str(output / 'smalltv_ycbcr.h'),
                              str(repository / 'include/display/ProgmemTable.h')])
    return compiled


env.AddBuildMiddleware(adapt_tables, '*Arduino_DataBus.cpp')
