# Running the cloth checks

Configure the native project with `DAO_BOX3D_ROOT` and `BUILD_TESTING=ON`.
From the repository root, use the directory of your configured build.

```sh
cmake --build ../box-build --target dao_portable_cloth
ctest --test-dir ../box-build -R '^portable_cloth$' -V
```

The default test runs on generated geometry. It covers stream validation,
strided input and output, pose and normals, pins, reaction impulses, wind,
gravity, sleep, freezing and motion after detachment.

## Optional PC data

Use `meshes.bin` from `probes/game_data.py` to rerun the 60-step gravity
experiment from `probes/cloth.cpp`. The second argument is optional. It
checks the row identities, counts and frame lengths and reports the mean
and maximum absolute differences in peak displacement. The solvers use
different constraints, so displacement differences are diagnostic.

```sh
../box-build/dao_portable_cloth /path/to/inputs/meshes.bin /path/to/controls/cloth.csv
```

To replay the PC cloth hierarchies with their authored settings and support
shapes, give the script an installation root and the path to the executable.
It sends the records through a pipe and leaves no extracted assets.

```sh
python3 -B native/tests/cloth_assets.py "/path/to/Dragon Age" ../box-build/dao_portable_cloth
```

Each fabric receives changing wind for 300 frames at 30 Hz. The test checks
that each has a support, free vertices move, support drift stays below
`0.0001` world units and every frame produces valid interleaved mesh data.
This fixture covers rigid transforms, colliding-shape attachments and
stationary supports. Animated actor updates and rendering require a campaign run.
