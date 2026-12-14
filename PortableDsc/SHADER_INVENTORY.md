# PDAFT / DivaGL

DivaGL shader_ft.cpp: 80 distinct vertex/fragment pairs with both source files.
Name matching only. Shared stages, renames and split passes require manual comparison.
IDA matches indicate string presence, not runtime usage.

## shader.farc

8140 entries, 8140 unique names, 67 families.
8140 unique names also in IDA.

| Family | VP | FP | IDA entries | DivaGL VP + FP (exact FP name or prefix) |
|---|---:|---:|---:|---|
| blinn_per_frag | 128 | 384 | 512 | blinn_per_frag + blinn_per_frag |
| blinn_per_vert | 128 | 192 | 320 | blinn_per_vert + blinn_per_vert |
| cloth_aniso | 0 | 1024 | 1024 | cloth_default + cloth_aniso |
| cloth_default | 48 | 1536 | 1584 | cloth_default + cloth_default |
| cloth_npr1 | 0 | 64 | 64 | cloth_default + cloth_npr1 |
| constant | 64 | 12 | 76 | constant + constant |
| contour | 2 | 4 | 6 | contour + contour, contour_npr + contour_npr |
| depth_peel | 2 | 2 | 4 | - |
| esm | 24 | 6 | 30 | esm_filter_erosion + esm_filter_erosion, esm_filter_min + esm_filter_min, esm_gauss + esm_gauss |
| esm_filter | 1 | 2 | 3 | esm_filter_erosion + esm_filter_erosion, esm_filter_min + esm_filter_min |
| esm_gauss | 1 | 2 | 3 | esm_gauss + esm_gauss |
| exposure | 3 | 3 | 6 | exposure_average + exposure_average, exposure_measure + exposure_measure, exposure_minify + exposure_minify |
| eye_ball | 2 | 2 | 4 | - |
| eye_lens | 2 | 4 | 6 | - |
| fade | 6 | 6 | 12 | - |
| fence_alpha | 8 | 4 | 12 | - |
| floor | 32 | 96 | 128 | floor + floor |
| fog_ptcl | 1 | 1 | 2 | fog_ptcl + fog_ptcl |
| font | 1 | 2 | 3 | font + font |
| glass_eye | 24 | 64 | 88 | glass_eye + glass_eye |
| glitter_particle | 12 | 192 | 204 | glitter_particle + glitter_particle |
| hair_aniso | 0 | 128 | 128 | - |
| hair_default | 192 | 192 | 384 | hair_default + hair_default |
| hair_npr1 | 0 | 32 | 32 | hair_default + hair_npr1 |
| imgfilter | 1 | 6 | 7 | - |
| item_blinn | 96 | 1024 | 1120 | item_blinn + item_blinn |
| lambert | 128 | 48 | 176 | lambert + lambert |
| leaf_particle | 1 | 1 | 2 | leaf_particle + leaf_particle |
| lit_proj | 8 | 24 | 32 | lit_proj + lit_proj |
| magnify | 8 | 8 | 16 | magnify_cone + magnify_cone, magnify_cone2 + magnify_cone2, magnify_diff + magnify_diff, magnify_diff2 + magnify_diff2, magnify_linear + magnify_linear |
| membrane | 4 | 8 | 12 | - |
| mlaa | 3 | 36 | 39 | mlaa_area + mlaa_area, mlaa_blend + mlaa_blend, mlaa_edge + mlaa_edge |
| movie | 1 | 2 | 3 | - |
| particle | 1 | 1 | 2 | particle + particle |
| pp_gauss | 2 | 2 | 4 | pp_gauss_cone + pp_gauss_cone, pp_gauss_usual + pp_gauss_usual |
| puddle | 8 | 32 | 40 | puddle + puddle |
| rain | 1 | 1 | 2 | rain + rain |
| reduce_tex | 18 | 18 | 36 | reduce_tex_reduce_2 + reduce_tex_reduce_2, reduce_tex_reduce_2_alphamask + reduce_tex_reduce_2_alphamask, reduce_tex_reduce_4 + reduce_tex_reduce_4, reduce_tex_reduce_4_extract + reduce_tex_reduce_4_extract, reduce_tex_reduce_composite_2 + reduce_tex_reduce_composite_2, reduce_tex_reduce_composite_4 + reduce_tex_reduce_composite_4, reduce_tex_reduce_composite_blur + reduce_tex_reduce_composite_blur |
| ripple | 1 | 2 | 3 | ripple + ripple, ripple_emit + ripple_emit |
| ripple_emit | 1 | 4 | 5 | ripple_emit + ripple_emit |
| shadowmap | 12 | 72 | 84 | - |
| show_vector | 16 | 1 | 17 | - |
| silhouette | 96 | 4 | 100 | silhouette + silhouette |
| simple | 8 | 12 | 20 | simple + simple, simple_reflect + simple_reflect, simple_refract + simple_refract |
| simple_reflect | 48 | 144 | 192 | simple_reflect + simple_reflect |
| simple_refract | 2 | 2 | 4 | simple_refract + simple_refract |
| skin_default | 48 | 128 | 176 | skin_default + skin_default |
| sky_default | 16 | 192 | 208 | sky_default + sky_default |
| snow_calc_normal | 1 | 1 | 2 | - |
| snow_footprint | 1 | 1 | 2 | - |
| snow_particle | 2 | 2 | 4 | snow_particle + snow_particle, snow_particle_cpu + snow_particle_cpu |
| snow_ring | 2 | 48 | 50 | - |
| snow_tex_space_light | 1 | 1 | 2 | - |
| sprite | 1 | 48 | 49 | sprite + sprite |
| sss_filter | 4 | 16 | 20 | sss_filter_gauss_2d + sss_filter_gauss_2d, sss_filter_min + sss_filter_min, sss_filter_min + sss_filter_min_npr |
| sss_skin | 8 | 64 | 72 | sss_skin + sss_skin |
| stage_blinn | 128 | 384 | 512 | stage_blinn + stage_blinn |
| star | 2 | 2 | 4 | star + star, star_milky_way + star_milky_way |
| sun | 1 | 1 | 2 | sun + sun, sun_no_textured + sun_no_textured |
| tights | 24 | 256 | 280 | tights + tights |
| tone_map | 2 | 72 | 74 | tone_map + tone_map, tone_map_npr1 + tone_map_npr1 |
| tone_map_npr1 | 0 | 16 | 16 | tone_map_npr1 + tone_map_npr1 |
| volume_light | 1 | 1 | 2 | - |
| water01 | 8 | 96 | 104 | water01 + water01 |
| water02 | 1 | 1 | 2 | - |
| water_particle | 1 | 1 | 2 | water_particle + water_particle |
| water_ring | 2 | 4 | 6 | - |

## shader_cg.farc

770 entries, 770 unique names, 20 families.
25 unique names also in IDA.

| Family | VP | FP | IDA entries | DivaGL VP + FP (exact FP name or prefix) |
|---|---:|---:|---:|---|
| blinn_per_vert | 36 | 96 | 0 | blinn_per_vert + blinn_per_vert |
| cloth_skin | 24 | 96 | 0 | - |
| cloth_skin_npr1 | 0 | 24 | 0 | - |
| exposure | 3 | 3 | 6 | exposure_average + exposure_average, exposure_measure + exposure_measure, exposure_minify + exposure_minify |
| fixed_func | 1 | 5 | 0 | - |
| imgfilter | 1 | 6 | 7 | - |
| magnify | 5 | 5 | 10 | magnify_cone + magnify_cone, magnify_cone2 + magnify_cone2, magnify_diff + magnify_diff, magnify_diff2 + magnify_diff2, magnify_linear + magnify_linear |
| pp_gauss | 1 | 1 | 0 | pp_gauss_cone + pp_gauss_cone, pp_gauss_usual + pp_gauss_usual |
| puddle | 1 | 8 | 0 | puddle + puddle |
| reduce_tex | 8 | 8 | 0 | reduce_tex_reduce_2 + reduce_tex_reduce_2, reduce_tex_reduce_2_alphamask + reduce_tex_reduce_2_alphamask, reduce_tex_reduce_4 + reduce_tex_reduce_4, reduce_tex_reduce_4_extract + reduce_tex_reduce_4_extract, reduce_tex_reduce_composite_2 + reduce_tex_reduce_composite_2, reduce_tex_reduce_composite_4 + reduce_tex_reduce_composite_4, reduce_tex_reduce_composite_blur + reduce_tex_reduce_composite_blur |
| ripple | 1 | 1 | 0 | ripple + ripple, ripple_emit + ripple_emit |
| ripple_emit | 1 | 1 | 0 | ripple_emit + ripple_emit |
| shadowmap | 2 | 4 | 0 | - |
| silhouette | 8 | 2 | 0 | silhouette + silhouette |
| simple_reflect | 16 | 1 | 0 | simple_reflect + simple_reflect |
| snow_particle | 1 | 1 | 0 | snow_particle + snow_particle, snow_particle_cpu + snow_particle_cpu |
| stage_blinn | 12 | 288 | 0 | stage_blinn + stage_blinn |
| sun | 1 | 1 | 2 | sun + sun, sun_no_textured + sun_no_textured |
| tone_map | 1 | 60 | 0 | tone_map + tone_map, tone_map_npr1 + tone_map_npr1 |
| water01 | 4 | 32 | 0 | water01 + water01 |

## Embedded renderer dispatch

Explicit program names in Diva3DRenderer.cpp cover 41 of 80 DivaGL pairs. This counts source references, not executed draws or equivalent custom GLSL.

| Vertex | Fragment | Dispatch |
|---|---|---|
| blinn_per_frag | blinn_per_frag | Material |
| blinn_per_vert | blinn_per_vert | Material |
| box4 | box4 | No direct binding |
| box8 | box8 | No direct binding |
| cloth_default | cloth_aniso | Material |
| cloth_default | cloth_default | Material |
| cloth_default | cloth_npr1 | Material |
| constant | constant | Material |
| contour | contour | Pass |
| contour_npr | contour_npr | Pass |
| copy | copy | No direct binding |
| dof_common | dof_downsample | No direct binding |
| dof_common | dof_gather_tile | No direct binding |
| dof_common | dof_main_filter | No direct binding |
| dof_common | dof_render_tile | No direct binding |
| dof_common | dof_upsample | No direct binding |
| esm_filter_erosion | esm_filter_erosion | Pass |
| esm_filter_min | esm_filter_min | Pass |
| esm_gauss | esm_gauss | Pass |
| exposure_average | exposure_average | Pass |
| exposure_measure | exposure_measure | Pass |
| exposure_minify | exposure_minify | Pass |
| floor | floor | Material |
| fog_ptcl | fog_ptcl | No direct binding |
| font | font | No direct binding |
| ghost | ghost | No direct binding |
| glass_eye | glass_eye | Material |
| glitter_particle | glitter_particle | No direct binding |
| hair_default | hair_default | Material |
| hair_default | hair_npr1 | Material |
| item_blinn | item_blinn | Material |
| lambert | lambert | Material |
| leaf_particle | leaf_particle | No direct binding |
| lit_proj | lit_proj | No direct binding |
| magnify_cone | magnify_cone | No direct binding |
| magnify_cone2 | magnify_cone2 | No direct binding |
| magnify_diff | magnify_diff | No direct binding |
| magnify_diff2 | magnify_diff2 | No direct binding |
| magnify_linear | magnify_linear | No direct binding |
| mlaa_area | mlaa_area | Pass |
| mlaa_blend | mlaa_blend | Pass |
| mlaa_edge | mlaa_edge | Pass |
| particle | particle | No direct binding |
| pp_gauss_cone | pp_gauss_cone | Pass |
| pp_gauss_usual | pp_gauss_usual | Pass |
| puddle | puddle | No direct binding |
| rain | rain | No direct binding |
| reduce_tex_reduce_2 | reduce_tex_reduce_2 | No direct binding |
| reduce_tex_reduce_2_alphamask | reduce_tex_reduce_2_alphamask | No direct binding |
| reduce_tex_reduce_4 | reduce_tex_reduce_4 | Pass |
| reduce_tex_reduce_4_extract | reduce_tex_reduce_4_extract | Pass |
| reduce_tex_reduce_composite_2 | reduce_tex_reduce_composite_2 | No direct binding |
| reduce_tex_reduce_composite_4 | reduce_tex_reduce_composite_4 | Pass |
| reduce_tex_reduce_composite_blur | reduce_tex_reduce_composite_blur | No direct binding |
| ripple | ripple | No direct binding |
| ripple_emit | ripple_emit | No direct binding |
| silhouette | silhouette | Material |
| simple | simple | Material |
| simple_reflect | simple_reflect | No direct binding |
| simple_refract | simple_refract | No direct binding |
| skin_default | skin_default | Material |
| sky_default | sky_default | Material |
| snow_particle | snow_particle | No direct binding |
| snow_particle_cpu | snow_particle_cpu | No direct binding |
| sprite | sprite | No direct binding |
| sss_filter_gauss_2d | sss_filter_gauss_2d | Pass |
| sss_filter_min | sss_filter_min | Pass |
| sss_filter_min | sss_filter_min_npr | Pass |
| sss_skin | sss_skin | Material |
| stage_blinn | stage_blinn | Material |
| star | star | No direct binding |
| star_milky_way | star_milky_way | No direct binding |
| sun | sun | No direct binding |
| sun_no_textured | sun_no_textured | No direct binding |
| tights | tights | Material |
| tone_map | tone_map | Pass |
| tone_map_npr1 | tone_map_npr1 | Pass |
| transparency | transparency | No direct binding |
| water01 | water01 | Material |
| water_particle | water_particle | No direct binding |

## Reproduction

The supplied diva.exe.i64 snapshot has 68453 functions. At 0x1405C1724 in
sub_1405C16C0 the game references ./rom/shader.farc. The string scan does
not establish which variants each PV draws or whether the Cg archive is loaded.

Export the list from IDAPython to a writable path.

```python
import idautils, re
with open("variants.txt", "w", encoding="ascii") as output:
    for s in idautils.Strings():
        if re.fullmatch(r"[\w.]+\.[fv]p", str(s), re.ASCII):
            print(str(s), file=output)
```

From the project root run the following command with the actual input paths.

```powershell
python PortableDsc/shader_inventory.py ROM_DIRECTORY AFTMods-master.zip --ida-names variants.txt --renderer PortableDsc/src/Diva3DRenderer.cpp
```

## Interpretation

The validation loop links all base pairs independently of scene rendering. The binding table tracks explicit program names selected in material code or linked for individual passes. Use runtime logs and frame comparisons to verify the effect in a particular PV. A missing direct binding may indicate a separate implementation, as with depth of field, or an unsupported effect. Archive names and GLSL pairs have different granularity.
