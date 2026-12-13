# Live tool remapping

Moves everything printed by one tool (extruder) to another tool in the project that is open
right now: no export, no reopening a file. All three entry points use the same code
(`src/slic3r-shared/src/Slic3r/Biz/ToolRemap.cpp`), which changes the model the same way the
tool dropdown in the object sidebar does, recolors the scene, restarts background slicing and
takes one undo snapshot (one Ctrl+Z reverts the whole remap).

What is remapped:

- objects whose effective tool is in the mapping (objects that inherit the print's tool are
  included when perimeters, infill and solid infill of the print use the same tool),
- parts, modifiers etc. that have their own tool set,
- explicit per-object / per-part overrides of `perimeter_extruder`, `infill_extruder`,
  `solid_infill_extruder`, `support_material_extruder`, `support_material_interface_extruder`
  and `wipe_tower_extruder` (can be turned off).

Parts that inherit their tool follow their object. Multi-material painting is not changed.
All pairs apply at once, so `2>5, 5>2` swaps two tools.

## 1. In the UI

The *Remap tools* dialog opens next to the object list. There are four ways in:

- the orange **Remap tools…** button in the *Tools in use* strip above the object list;
- a tool chip in that strip (colour, number, part count), which opens the dialog with that tool's
  row first;
- right-click an object, a part or several objects → *Remap tools…* (starts scoped to the selection);
- *Menu → Edit → Remap tools…*.

The dialog lists every tool that prints a part, with its colour and part count. Pick the new tool
on a row with the colour buttons; rows can trade tools (3 → 5 and 5 → 3 swaps them). *Apply to*
switches between the whole project and the selected objects, and a toggle includes per-feature
tool overrides. The summary shows how many parts change, and *Remap N parts* applies everything
as one undo step. Painted areas are not changed.

## 2. From a Lua plugin

```lua
info = {
    id = "com.example.remap",
    type = "project.plugin",
    title = "Remap tools",
    menu = "Tools/Remap",
    params = {
        {name = "from", label = "From tool", type = "int", default = 1},
        {name = "to",   label = "To tool",   type = "int", default = 2},
    }
}

function execute(params)
    local p = api.project
    print("Printer has " .. p:tool_count() .. " tools")
    for _, row in ipairs(p:tool_assignments()) do
        print(row.object_name, row.volume_name or "", row.type, row.extruder, row.effective)
    end
    local r = p:remap_tools({ [params.from] = params.to })   -- opts: { objects = {id, ...}, features = false }
    print(r.objects_changed .. " objects, " .. r.volumes_changed .. " parts changed")
    -- single element: p:set_tool(object_id, volume_id_or_nil, tool)   (tool 0 = inherit)
end
```

New `ProjectApi` methods: `tool_count()`, `tool_assignments()`, `set_tool(object_id, volume_id, tool)`,
`remap_tools(mapping, opts)`. `ModelElement` (returned by `add_object`) got `object_id` and `volume_id`.

## 3. From another program (e.g. an MCP server)

Start the **same** PrusaSlicer executable that is running, with `--single-instance` and a
`prusaslicer://tools/...` URL. The new process hands the URL to the running instance and exits:

```
PrusaSlicer.exe --single-instance "prusaslicer://tools/list?id=req1"
PrusaSlicer.exe --single-instance "prusaslicer://tools/remap?id=req2&map=2:5,5:2"
PrusaSlicer.exe --single-instance "prusaslicer://tools/remap?id=req3&map=1:3&objects=12,15&features=0"
```

The running instance answers in `<data_dir>/cache/tool_commands/<id>.json`
(`id`: letters, digits, `-`, `_`, at most 64 characters), e.g.

```json
{
  "id": "req2", "command": "remap", "ok": true,
  "objects_changed": 3, "volumes_changed": 1, "feature_overrides_changed": 0,
  "project": "Benchy", "tool_count": 8, "default_tool": 1,
  "parts": [
    {"object_id": 12, "object_name": "Benchy", "type": "object", "extruder": 5, "effective": 5},
    {"object_id": 12, "object_name": "Benchy", "volume_id": 13, "volume_name": "hull", "type": "part", "extruder": 0, "effective": 5}
  ]
}
```

On errors `ok` is false and `error` says why. Commands are only executed by the primary
instance, on the main thread, like `prusaslicer://open` links.
