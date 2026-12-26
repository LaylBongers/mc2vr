# Asset editor (GTK4)

The mod's asset editor, `mc2vr_editor` (`src/editor/`), since 2026-12-26: a GTK4 editing environment over the asset library ([asset_library.md](asset_library.md)) for the asset files ([mod_assets.md](mod_assets.md)). An asset browser on the left, a tab per open asset on the right, each tab an editor picked by the asset's kind. A tab edits **one layer (one asset file), never the resolved result**, shows the resolved asset with each key's provenance, previews models in a 3D viewport, and writes the file in the canonical form. Native Linux; win64 later ([OPEN](#open)), never win32.

## Run

```
./launch_editor.sh [--open rigs/player_gear.toml]... [--host models/pmc_hum_jen.toml]
```

- Configures `build/editor` from `src/assets` if needed (the library's standalone project), builds `mc2vr_editor`, starts it on the repo's `assets/` with `--game-data <GAME_DIR>/data` from `launch.conf`. Extra arguments go to the editor. Exits non-zero with a message if pkg-config doesn't find GTK4 (≥ 4.10) and libepoxy.
- Editor options: `--assets <dir>` (default: the `assets/` of the repo found above the executable, else of the source tree it was built from), `--game-data <dir>` (else `$MC2VR_GAME_DATA`, else `launch.conf`), `--glb-dir <dir>` (rigid models' exported `.glb`, default `build/assets`, made by the wad build), `--open <file>` (repeatable: a tab each, the last shown, its folder revealed in the browser), `--host <file>` (the preview host of fragments opened at start), `--screenshot <out.png>` (writes the shown tab's first viewport frame and `<out.png>.window.png`, only the window for a tab without a viewport, then quits: a scripted look at the UI).
- Using it: the browser is a file browser: pick a folder in the tree, its subfolders and assets show in the list below (the search filters that list by name). Double-click (or Enter) an asset to open it in a tab, or focus its tab; a folder row opens the folder. Each tab has a toolbar: Save, Revert (asks first), Frame (editors with a viewport). Ctrl+S saves the shown tab, Ctrl+Shift+S / the header's Save all every file, Ctrl+W / the tab's × closes the tab (unsaved: Save / Discard / Cancel; Discard reverts the layer, so other tabs stop seeing the edits). The tab label gets `*` while its file has unsaved edits; closing the window with any asks Save all / Discard / Cancel.
- Without game data: browser, rigid models, scripts and the raw keys work; stock-based views (model overrides, templates, fragments' previews) say they need it.

## Build

- `src/assets`' standalone project adds `src/editor` (`cmake -S src/assets -B build/editor`); `cmake/host_packager` (the wad build) doesn't, so the wad never depends on GTK.
- **GTK4 and libepoxy are system dependencies found with pkg-config, never vendored** (far too large). Without them the configure prints `mc2vr_editor: skipped (…)` and builds everything else (library, packager, the GTK-free app model).
- win64: needs a MinGW GTK4 + epoxy from the system or MSYS2 (`x86_64-w64-mingw32` pkg-config), not vendored; the code has no Linux-only API (`/proc/self/exe` / `GetModuleFileNameW` find the executable; a save replaces the file with `MoveFileExW` on Windows).

## Architecture

- **`src/assets/` additions** (GTK-free):
  - `toml_writer`: the [canonical form](#canonical-form).
  - `layer`: `Layer` = one asset file under edit (`set` / `erase` / `replace` by key path, `save`, `revert`, `dirty`). Edits go into the in-memory `Assets` (`Assets::set_data`), so resolving and building see unsaved layers. `save` checks the canonical text reads back identical, then writes through a temp file replacing the file in one step (`rename`; `MoveFileExW(MOVEFILE_REPLACE_EXISTING)` on Windows).
  - `preview`: a Model's LOD0 triangles in model space with normals, plus the rest skeleton. Rigid meshes are placed by the rest matrix of their SEGM node; SKIN meshes are already in model space ([asset_pipeline.md](reverse_engineering/asset_pipeline.md)). Normals come from the stream (FLOAT16_4 / FLOAT3), else smooth ones are computed.
- **`src/editor/model/`** (`mc2vr_editor_model`, no GTK): the logic; the GTK code stays thin.
  - `Project` = asset dir + game data + the **open documents** (`open` returns the open one and focuses it, `find`, `focus`, `current`, `close` refusing a dirty one unless `discard`, which reverts it), `dirty_files`, `save_all`.
  - `Document` = one tab's state over one `Layer`: the fragment's preview host, the selected record, properties, records, edits, the cached view, `save` / `revert`. Unsaved layers stay in memory (they are part of what every document resolves) until saved or reverted. `depends_on()` = the files it resolves from: its own, the host's (a fragment), the target's includes, our parents (`inherits` → our asset of that name and kind).
  - **Notifications (cross-tab refresh):** observers (`subscribe`) get a `Change` {type: Edited / Saved / Reverted / View (preview host) / Selection / Preview / Opened / Closed / Focused, file, affected documents}. On a layer change every open document depending on the file (or a fragment whose includers changed, its host moved off a former includer) is invalidated (view dropped) and listed as affected. Selection and Preview concern one document's view only: nothing is rebuilt. E.g. moving the belt record in `rigs/player_gear` redraws an open `pmc_hum_jen` tab; editing a model's `include` updates the fragment tab's host list.
  - **Properties:** the resolved asset flattened (`resolve` on the asset, or on the fragment's host). Each key has an `Origin`: *this file*, *fragment*, *parent* (another of our files, e.g. the host's own keys), *stock*. Tables holding an edit start expanded. Kinds that don't inherit (rigid_model, script) show the file's keys.
  - **Edits:** `set_property(path, TOML text)` sets a leaf in the layer. The edit is checked by resolving (and building a model target), and rolled back with the error if that fails (e.g. a stock node's field, a missing parent). `reset_property` removes the key so it is inherited again. `set_record` writes only the offset / rotation components that changed: unchanged ones keep their authored value and int / float type.
  - **View:** the model the packager would build from the current layers (`build_override`; for a rigid_model the reference variant from its `.glb`), rebuilt lazily after a change it depends on (only when a viewport shows it). Immutable once published: `mesh` (the built `Preview`, shared) + `nodes` (the skeleton drawn) + node names + the records' node indices and names (`node_of`). The selection isn't part of it. Record nodes are found by name hash; nodes are named from every layer's records (an includer names a fragment's). `set_property`'s checking build becomes the new view (no second build). **Transform preview** (the cheap path a gizmo drag needs): `preview_record(name, offset, rotation)` publishes a new View sharing the mesh, the record's node moved (`rigs::record_rest`, what the build stores) and the records below it shifted, without touching the layer; the drag's end commits with `set_record` (a full rebuild). Other tabs see the move at the commit.
  - `browser`: the browser's data. A `Browser` holds **roots**, each a `BrowserSource` (`label`, `read_only`, `folders`, `entries`); it builds each root's `FolderNode` tree (directories, hidden ones skipped; `assets` = the folder's own count, `total` = with its subfolders). `list(root, folder, filter)` = the entries directly in the folder (a file browser; the root's own: none for the asset dir), filtered by name (`matches`: case-insensitive substring); `find(root, id)` = an entry by id. `AssetDirSource` = the asset directory (asset files only: no `package.toml`, `.lua`, `.blend`). A second root is one more `add_root` ([Stock root, OPEN](#open)).
  - `registry`: `EditorRegistry<Factory>` = asset kind → factory, with a fallback so every kind opens. The app instantiates it with `GType` (the editor class; `g_object_new` is the factory).
  - `camera`: the orbit camera.
- **`src/editor/render/`** (`mc2vr_editor_render`, libepoxy, no GTK): GL 3.3 core. Untextured two-sided headlight shading, a ground grid at y = 0, bones as amber lines (records' links cyan), records as XYZ axes (red / green / blue; the selected one larger). Skeleton and markers are drawn over the mesh. `set_view` uploads the mesh only when it isn't the one drawn (a preview or a selection keeps it), the skeleton always; `draw(w, h, camera, selected)` rebuilds only the markers on a new selection. It draws into the bound framebuffer (size in device pixels, from the GL area's `resize`); desktop GL only (`gtk_gl_area_set_allowed_apis(GDK_GL_API_GL)`, GTK ≥ 4.12); one `Renderer` per viewport (each `GtkGLArea` has its own context).
- **`src/editor/app/`** (GTK4 C API, C++ inside): [GObject widget classes](#widgets) composed by `Mc2vrEditorWindow` (`window.cpp`, a `GtkApplicationWindow` subclass): header bar (Save all), `Mc2vrAssetBrowser` | a `GtkNotebook` of editors (a placeholder when none), a status line (the widgets' `message` signals). The window subscribes to the Project and forwards each `Change` to the affected tabs (`_view_changed` for Selection / Preview, else `_document_changed`); it opens a browser activation through the registry.
- **Actions:** the window's `win.save` (activates the shown editor's `editor.save`), `win.save-all`, `win.close-tab`, enabled from the state (accels Ctrl+S, Ctrl+Shift+S, Ctrl+W via `gtk_application_set_accels_for_action`). Each editor installs `editor.save`, `editor.revert` (a confirmation first), `editor.frame` (`gtk_widget_class_install_action`), enabled per instance (save / revert while dirty, frame only with a viewport); its toolbar's buttons name them.
- **Lifetime:** closing a tab calls `mc2vr_asset_editor_close` first (its pending refresh cancelled, its components and their sources dropped, the `Document*` cleared; the editor then does nothing), then removes the page, then `Project::close` deletes the document. A close dialog's answer applies only if the same editor widget is still the file's tab. The window's dispose closes every editor the same way.

## Widgets

Each is a `GtkWidget` subclass (`G_DECLARE_FINAL_TYPE` / `G_DECLARE_DERIVABLE_TYPE`) laid out by a `GtkBinLayout` around one child, its C++ state in an `Impl` created in `_init`, deleted in `_finalize` (`app/gobject_util.hpp`: child, `message` signal and relay helpers). State goes out through properties and signals; the window never touches their insides.

```
Mc2vrEditorWindow             window.hpp          the window; actions win.save, win.save-all, win.close-tab
Mc2vrAssetBrowser             asset_browser.hpp   folder tree (GtkTreeListModel) / search + the folder's subfolders and assets
                                                  (GtkListView over a GtkFilterListModel of Mc2vrBrowserItem)
                                                  signal asset-activated(root, id); props root, folder; _reveal, _reload
Mc2vrBrowserItem (GObject)    browser_item.hpp    a list row: root, is-folder, path, id, name, asset-kind, read-only, icon-name
Mc2vrAssetEditor (derivable)  asset_editor.hpp    one tab over a Document: props document (construct-only), file, kind,
                                                  title ("*name" when dirty), dirty; signal message; a toolbar;
                                                  actions editor.save, editor.revert, editor.frame;
                                                  vfuncs build, refresh, view_changed, save, revert, frame; _close
├─ Mc2vrGenericEditor (derivable)                 properties: the fallback (script, any unregistered kind)
│  └─ Mc2vrTemplateEditor                         + a note (rows read-only): template, template_fragment
├─ Mc2vrModelEditor (derivable)                   viewport | records + properties: model
│  └─ Mc2vrModelFragmentEditor                    + host picker (chains up build / refresh): model_fragment
└─ Mc2vrRigidModelEditor                          viewport | properties: rigid_model
components (components.hpp), over a Document, each with signal message:
  Mc2vrViewport          GtkGLArea + Renderer + orbit camera + status; signal frame-rendered(w, h); _refresh, _frame
  Mc2vrPropertiesPanel   resolved keys with provenance, filter, editable leaves; _refresh(now) (coalesced)
  Mc2vrRecordList        the layer's records, offset / rotation spin buttons (live)
  Mc2vrHostPicker        a fragment's preview host + "included by"
```

- An edit in a component goes to the `Document`; what it changes comes back as a notification → `_document_changed` → one `refresh` on idle (coalescing a spin drag; never rebuilding a widget inside its own handler) → the components' `_refresh`. A selection or a transform preview → `_view_changed` → `view_changed` (default: redraw the viewport; the model editor also updates the record list). Only a mapped editor refreshes: a hidden tab owes it and catches up when shown (`map`); a viewport builds its view only when mapped. `title` / `dirty` update at once (the tab label is bound to `title`).
- **Adding an editor for a kind:** subclass `Mc2vrAssetEditor` (or an editor to extend: chain up `build` / `refresh` as `Mc2vrModelFragmentEditor` does) in `app/editors.cpp`; in `build`, create components over `mc2vr_asset_editor_get_document`, register each with `_add_component` (relays `message`) and a viewport with `_set_viewport` (Frame, screenshots), set the layout with `_set_content`; in `refresh`, refresh the components. Override `save` / `revert` only if the editor holds state of its own. Then `r.add("<kind>", MC2VR_TYPE_<X>_EDITOR)` in `editor_registry()`. New logic (what to show, how an edit is written) goes into `Document` / the model.
- **Adding a component:** a final `GtkWidget` subclass in `components.cpp` taking the `Document*` in `_new`, emitting `message`, with a `_refresh`.

## Canonical form

What `write_toml` writes (and `mc2vr_packager format [--check]` applies to a whole asset dir):

- No comments, no format preservation. Key order carries no meaning: keys are sorted (by bytes), except that `kind` comes first at the top level. Arrays keep their order (rows, `include`, `remove`, vectors).
- In a section: plain values first, then sub-tables as `[a.b]` headers, rows as `[[a]]`. A header is written only where it carries lines or is an empty table (an empty table is data: a fieldless component). Below the top level, a sub-table with exactly one plain value is a dotted line (`"DefaultLib.hair".flags = […]`, as the head-hiding tables).
- Keys are bare where possible, else basic-quoted. Strings are basic, or literal (`'…'`) when they hold a backslash and can be (the package's block path).
- Numbers keep their type: ints as ints; floats in the shortest round-trip form, always with a `.` or exponent (`1.0`, `-0.0`, `1e-05`, `inf`, `nan`). The build tells `0` from `0.0` (an integer field refuses a float).
- Parse → write → parse gives identical data (kinds and float bits), and the output is a fixed point.

## OPEN

- **Stock root in the browser** (agreed goal): a read-only `BrowserSource` listing the game's own models and templates from the game data (`WadReader` / the template database), opened read-only, with "create an override" writing a new layer (`inherits` = its name) into the asset dir and opening it. The browser and registry take it without rework (`Browser::add_root`; the window refuses read-only activations for now).
- File watching: the browser doesn't rescan on disk changes (`mc2vr_asset_browser_reload` exists, nothing calls it yet); new asset files from the editor are part of "New layers" below.
- Textures in the viewport (materials → stock textures by hash, DXT decode); per-material colours.
- win64 build against a MinGW GTK4 (MSYS2), and its packaging next to the launcher. The app uses no Linux-only API; GTK ≥ 4.10, GLib ≥ 2.74 calls (`G_CONNECT_DEFAULT`, `g_idle_add_once`).
- Translate / rotate gizmo and picking records in the viewport (numeric fields only for now; the spin buttons commit each step with `set_record`, a drag should use `preview_record` and commit at its end).
- Template editing UI (a template editor of its own: today properties + a note): row arrays are read-only in the panel (rows are set whole: an "edit rows" action that restates the inherited rows into the layer); new components / rows; schema-aware value widgets (enums, names, flags) instead of TOML text.
- Schema-declared editability: stock node fields show as editable entries and are refused on commit. The schema should say what's settable.
- New layers from the editor: new asset files, adding records / includes; undo / redo history (`Layer::replace` is the hook).
- Triangle selection and mesh edits; LOD switch; the skinned pose (rest pose only).
- Source positions of keys for error highlighting (toml++ has them; not carried into `Value`).
- GTK warnings `GtkGizmo (slider) reported min width -2` at start: from the scrollbars under the current theme, not traced.
- Script editor: generic for now (the `.toml`'s keys); a Lua source view / the transcription check ([mod_scripts.md](mod_scripts.md)) would be its own editor.
