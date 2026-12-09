#include "display-serializer.hpp"
#include <util/dstr.h>
#include <util/platform.h>
#include <sstream>

namespace AeriaDisplay {

obs_data_t* DisplaySerializer::SaveToObsData(const DisplayConfig& config) {
    obs_data_t* root = obs_data_create();
    obs_data_set_string(root, "active_canvas_id", config.active_canvas_id.c_str());
    obs_data_set_bool(root, "snapping_enabled", config.snapping_enabled);
    obs_data_set_double(root, "snap_distance", config.snap_distance);

    obs_data_array_t* canvasArray = obs_data_array_create();
    for (const auto& canvas : config.canvases) {
        obs_data_t* cData = obs_data_create();
        obs_data_set_string(cData, "id", canvas.id.c_str());
        obs_data_set_string(cData, "name", canvas.name.c_str());
        obs_data_set_int(cData, "width", canvas.width);
        obs_data_set_int(cData, "height", canvas.height);
        obs_data_set_int(cData, "projector_monitor", canvas.projector_monitor);
        obs_data_set_bool(cData, "window_projector_open", canvas.window_projector_open);

        obs_data_array_t* srcArray = obs_data_array_create();
        for (const auto& src : canvas.sources) {
            obs_data_t* sData = obs_data_create();
            obs_data_set_string(sData, "id", src.id.c_str());
            obs_data_set_string(sData, "name", src.name.c_str());
            obs_data_set_int(sData, "type", static_cast<int>(src.type));
            obs_data_set_string(sData, "target_name", src.target_name.c_str());
            if (src.type == SourceType::Canvas) {
                obs_data_set_int(sData, "canvas_feed", static_cast<int>(src.canvas_feed));
            }
            obs_data_set_bool(sData, "visible", src.visible);
            obs_data_set_bool(sData, "locked", src.locked);

            // Input transform
            obs_data_t* inData = obs_data_create();
            obs_data_set_double(inData, "x", src.input.x);
            obs_data_set_double(inData, "y", src.input.y);
            obs_data_set_double(inData, "width", src.input.width);
            obs_data_set_double(inData, "height", src.input.height);
            obs_data_set_double(inData, "crop_left", src.input.crop_left);
            obs_data_set_double(inData, "crop_top", src.input.crop_top);
            obs_data_set_double(inData, "crop_right", src.input.crop_right);
            obs_data_set_double(inData, "crop_bottom", src.input.crop_bottom);
            obs_data_set_double(inData, "rotation", src.input.rotation);
            obs_data_set_bool(inData, "flip_h", src.input.flip_h);
            obs_data_set_bool(inData, "flip_v", src.input.flip_v);
            obs_data_set_double(inData, "opacity", src.input.opacity);
            // Frame masking
            obs_data_set_double(inData, "mask_left", src.input.mask_left);
            obs_data_set_double(inData, "mask_top", src.input.mask_top);
            obs_data_set_double(inData, "mask_right", src.input.mask_right);
            obs_data_set_double(inData, "mask_bottom", src.input.mask_bottom);
            obs_data_set_bool(inData, "mask_invert", src.input.mask_invert);
            obs_data_set_double(inData, "mask_feather", src.input.mask_feather);
            obs_data_set_obj(sData, "input", inData);

            // TestCard settings
            if (src.type == SourceType::TestCard) {
                obs_data_t* tcData = obs_data_create();
                obs_data_set_int(tcData, "seed", (long long)src.testcard.seed);
                obs_data_set_int(tcData, "brightness", src.testcard.brightness);
                obs_data_set_int(tcData, "cabinet_size", src.testcard.cabinet_size);
                obs_data_set_bool(tcData, "draw_checker", src.testcard.draw_checker);
                obs_data_set_bool(tcData, "draw_crosshair", src.testcard.draw_crosshair);
                obs_data_set_bool(tcData, "draw_circle", src.testcard.draw_circle);
                obs_data_set_bool(tcData, "show_label", src.testcard.show_label);
                obs_data_set_double(tcData, "label_scale", src.testcard.label_scale);
                obs_data_set_bool(tcData, "gradient_sweep", src.testcard.gradient_sweep);
                obs_data_set_bool(tcData, "gradient_per_frame", src.testcard.gradient_per_frame);
                obs_data_set_obj(sData, "testcard", tcData);
                obs_data_release(tcData);
            }
            obs_data_release(inData);

            // Output masking shape
            if (src.type == SourceType::OutputMask) {
                obs_data_t* omData = obs_data_create();
                obs_data_set_int(omData, "shape", static_cast<int>(src.output_mask.shape));
                obs_data_set_bool(omData, "invert", src.output_mask.invert);
                obs_data_set_double(omData, "feather", src.output_mask.feather);
                obs_data_array_t* ptsArray = obs_data_array_create();
                for (const auto& p : src.output_mask.points) {
                    obs_data_t* ptData = obs_data_create();
                    obs_data_set_double(ptData, "x", p.x);
                    obs_data_set_double(ptData, "y", p.y);
                    obs_data_array_push_back(ptsArray, ptData);
                    obs_data_release(ptData);
                }
                obs_data_set_array(omData, "points", ptsArray);
                obs_data_array_release(ptsArray);
                obs_data_set_obj(sData, "output_mask", omData);
                obs_data_release(omData);
            }

            // Output transform
            obs_data_t* outData = obs_data_create();
            obs_data_set_int(outData, "edit_mode", static_cast<int>(src.output.edit_mode));
            obs_data_set_double(outData, "pos_x", src.output.pos_x);
            obs_data_set_double(outData, "pos_y", src.output.pos_y);
            obs_data_set_double(outData, "width", src.output.width);
            obs_data_set_double(outData, "height", src.output.height);
            obs_data_set_double(outData, "scale_x", src.output.scale_x);
            obs_data_set_double(outData, "scale_y", src.output.scale_y);
            obs_data_set_double(outData, "rotation", src.output.rotation);
            obs_data_set_bool(outData, "flip_h", src.output.flip_h);
            obs_data_set_bool(outData, "flip_v", src.output.flip_v);
            obs_data_set_int(outData, "subdivision_x", src.output.subdivisionX);
            obs_data_set_int(outData, "subdivision_y", src.output.subdivisionY);
            // Legacy field for backward compat
            obs_data_set_int(outData, "subdivision", src.output.subdivisionX);

            // Corners (4 points)
            obs_data_array_t* cornersArray = obs_data_array_create();
            for (int i = 0; i < 4; ++i) {
                obs_data_t* ptData = obs_data_create();
                obs_data_set_double(ptData, "x", src.output.corners[i].x);
                obs_data_set_double(ptData, "y", src.output.corners[i].y);
                obs_data_array_push_back(cornersArray, ptData);
                obs_data_release(ptData);
            }
            obs_data_set_array(outData, "corners", cornersArray);
            obs_data_array_release(cornersArray);

            // Grid points
            if (!src.output.grid_points.empty()) {
                obs_data_array_t* gridArray = obs_data_array_create();
                for (const auto& gp : src.output.grid_points) {
                    obs_data_t* ptData = obs_data_create();
                    obs_data_set_double(ptData, "x", gp.x);
                    obs_data_set_double(ptData, "y", gp.y);
                    obs_data_array_push_back(gridArray, ptData);
                    obs_data_release(ptData);
                }
                obs_data_set_array(outData, "grid_points", gridArray);
                obs_data_array_release(gridArray);
            }

            obs_data_set_obj(sData, "output", outData);
            obs_data_release(outData);

            obs_data_array_push_back(srcArray, sData);
            obs_data_release(sData);
        }
        obs_data_set_array(cData, "sources", srcArray);
        obs_data_array_release(srcArray);

        obs_data_array_push_back(canvasArray, cData);
        obs_data_release(cData);
    }
    obs_data_set_array(root, "canvases", canvasArray);
    obs_data_array_release(canvasArray);

    return root;
}

bool DisplaySerializer::LoadFromObsData(DisplayConfig& config, obs_data_t* data) {
    if (!data) return false;

    config.canvases.clear();
    const char* activeId = obs_data_get_string(data, "active_canvas_id");
    config.active_canvas_id = activeId ? activeId : "";
    config.snapping_enabled = obs_data_get_bool(data, "snapping_enabled");
    config.snap_distance = static_cast<float>(obs_data_get_double(data, "snap_distance"));
    if (config.snap_distance <= 0.0f) config.snap_distance = 10.0f;

    obs_data_array_t* canvasArray = obs_data_get_array(data, "canvases");
    if (canvasArray) {
        size_t cCount = obs_data_array_count(canvasArray);
        for (size_t cIdx = 0; cIdx < cCount; ++cIdx) {
            obs_data_t* cData = obs_data_array_item(canvasArray, cIdx);
            if (!cData) continue;

            VirtualCanvas vc;
            const char* cid = obs_data_get_string(cData, "id");
            const char* cname = obs_data_get_string(cData, "name");
            vc.id = cid ? cid : "";
            vc.name = cname ? cname : "Canvas";
            vc.width = static_cast<uint32_t>(obs_data_get_int(cData, "width"));
            vc.height = static_cast<uint32_t>(obs_data_get_int(cData, "height"));
            if (vc.width == 0) vc.width = 1920;
            if (vc.height == 0) vc.height = 1080;
            vc.projector_monitor = static_cast<int>(obs_data_get_int(cData, "projector_monitor"));
            vc.window_projector_open = obs_data_get_bool(cData, "window_projector_open");

            obs_data_array_t* srcArray = obs_data_get_array(cData, "sources");
            if (srcArray) {
                size_t sCount = obs_data_array_count(srcArray);
                for (size_t sIdx = 0; sIdx < sCount; ++sIdx) {
                    obs_data_t* sData = obs_data_array_item(srcArray, sIdx);
                    if (!sData) continue;

                    CanvasSource cs;
                    const char* sid = obs_data_get_string(sData, "id");
                    const char* sname = obs_data_get_string(sData, "name");
                    const char* starget = obs_data_get_string(sData, "target_name");
                    cs.id = sid ? sid : "";
                    cs.name = sname ? sname : "Source";
                    cs.type = static_cast<SourceType>(obs_data_get_int(sData, "type"));
                    cs.target_name = starget ? starget : "";
                    if (cs.type == SourceType::Canvas) {
                        cs.canvas_feed = (obs_data_get_int(sData, "canvas_feed") == 1)
                                             ? CanvasFeed::Output : CanvasFeed::Input;
                    }
                    cs.visible = obs_data_has_user_value(sData, "visible") ? obs_data_get_bool(sData, "visible") : true;
                    cs.locked = obs_data_get_bool(sData, "locked");

                    obs_data_t* inData = obs_data_get_obj(sData, "input");
                    if (inData) {
                        cs.input.x = static_cast<float>(obs_data_get_double(inData, "x"));
                        cs.input.y = static_cast<float>(obs_data_get_double(inData, "y"));
                        cs.input.width = static_cast<float>(obs_data_get_double(inData, "width"));
                        cs.input.height = static_cast<float>(obs_data_get_double(inData, "height"));
                        cs.input.crop_left = static_cast<float>(obs_data_get_double(inData, "crop_left"));
                        cs.input.crop_top = static_cast<float>(obs_data_get_double(inData, "crop_top"));
                        cs.input.crop_right = static_cast<float>(obs_data_get_double(inData, "crop_right"));
                        cs.input.crop_bottom = static_cast<float>(obs_data_get_double(inData, "crop_bottom"));
                        cs.input.rotation = static_cast<float>(obs_data_get_double(inData, "rotation"));
                        cs.input.flip_h = obs_data_get_bool(inData, "flip_h");
                        cs.input.flip_v = obs_data_get_bool(inData, "flip_v");
                        cs.input.opacity = static_cast<float>(obs_data_get_double(inData, "opacity"));
                        if (cs.input.opacity <= 0.0f) cs.input.opacity = 1.0f;
                        // Frame masking
                        cs.input.mask_left = static_cast<float>(obs_data_get_double(inData, "mask_left"));
                        cs.input.mask_top = static_cast<float>(obs_data_get_double(inData, "mask_top"));
                        cs.input.mask_right = static_cast<float>(obs_data_get_double(inData, "mask_right"));
                        cs.input.mask_bottom = static_cast<float>(obs_data_get_double(inData, "mask_bottom"));
                        cs.input.mask_invert = obs_data_get_bool(inData, "mask_invert");
                        cs.input.mask_feather = static_cast<float>(obs_data_get_double(inData, "mask_feather"));
                        obs_data_release(inData);
                    }


                    // TestCard load (kompatibel dengan skema lama)
                    if (cs.type == SourceType::TestCard) {
                        obs_data_t* tcData = obs_data_get_obj(sData, "testcard");
                        if (tcData) {
                            if (obs_data_has_user_value(tcData, "seed"))
                                cs.testcard.seed = (uint32_t)obs_data_get_int(tcData, "seed");
                            if (obs_data_has_user_value(tcData, "brightness"))
                                cs.testcard.brightness = (int)obs_data_get_int(tcData, "brightness");
                            if (obs_data_has_user_value(tcData, "cabinet_size"))
                                cs.testcard.cabinet_size = (int)obs_data_get_int(tcData, "cabinet_size");
                            else if (obs_data_has_user_value(tcData, "cabinet_w")) // legacy field
                                cs.testcard.cabinet_size = (int)obs_data_get_int(tcData, "cabinet_w");
                            if (obs_data_has_user_value(tcData, "draw_checker"))
                                cs.testcard.draw_checker = obs_data_get_bool(tcData, "draw_checker");
                            if (obs_data_has_user_value(tcData, "draw_crosshair"))
                                cs.testcard.draw_crosshair = obs_data_get_bool(tcData, "draw_crosshair");
                            if (obs_data_has_user_value(tcData, "draw_circle"))
                                cs.testcard.draw_circle = obs_data_get_bool(tcData, "draw_circle");
                            if (obs_data_has_user_value(tcData, "show_label"))
                                cs.testcard.show_label = obs_data_get_bool(tcData, "show_label");
                            if (obs_data_has_user_value(tcData, "label_scale"))
                                cs.testcard.label_scale = (float)obs_data_get_double(tcData, "label_scale");
                            if (obs_data_has_user_value(tcData, "gradient_sweep"))
                                cs.testcard.gradient_sweep = obs_data_get_bool(tcData, "gradient_sweep");
                            if (obs_data_has_user_value(tcData, "gradient_per_frame"))
                                cs.testcard.gradient_per_frame = obs_data_get_bool(tcData, "gradient_per_frame");

                            if (cs.testcard.cabinet_size < 8) cs.testcard.cabinet_size = 64;
                            if (cs.testcard.brightness < 10) cs.testcard.brightness = 10;
                            if (cs.testcard.brightness > 90) cs.testcard.brightness = 90;
                            if (cs.testcard.label_scale < 0.1f) cs.testcard.label_scale = 1.0f;
                            obs_data_release(tcData);
                        }
                    }
                    if (cs.type == SourceType::OutputMask) {
                        obs_data_t* omData = obs_data_get_obj(sData, "output_mask");
                        if (omData) {
                            cs.output_mask.shape = static_cast<MaskShape>(obs_data_get_int(omData, "shape"));
                            cs.output_mask.invert = obs_data_get_bool(omData, "invert");
                            cs.output_mask.feather = static_cast<float>(obs_data_get_double(omData, "feather"));
                            obs_data_array_t* ptsArray = obs_data_get_array(omData, "points");
                            if (ptsArray) {
                                size_t count = obs_data_array_count(ptsArray);
                                cs.output_mask.points.clear();
                                for (size_t pi = 0; pi < count; ++pi) {
                                    obs_data_t* ptData = obs_data_array_item(ptsArray, pi);
                                    if (ptData) {
                                        cs.output_mask.points.push_back(Point2D(
                                            static_cast<float>(obs_data_get_double(ptData, "x")),
                                            static_cast<float>(obs_data_get_double(ptData, "y"))));
                                        obs_data_release(ptData);
                                    }
                                }
                                obs_data_array_release(ptsArray);
                            }
                            obs_data_release(omData);
                        }
                        // Freeform lama dimigrasikan ke Rectangle (polygon bebas).
                        if (cs.output_mask.shape == MaskShape::Pen) {
                            cs.output_mask.shape = MaskShape::Rectangle;
                        }
                        cs.output_mask.EnsureValid();
                    }

                    obs_data_t* outData = obs_data_get_obj(sData, "output");
                    if (outData) {
                        cs.output.edit_mode = static_cast<OutputEditMode>(obs_data_get_int(outData, "edit_mode"));
                        cs.output.pos_x = static_cast<float>(obs_data_get_double(outData, "pos_x"));
                        cs.output.pos_y = static_cast<float>(obs_data_get_double(outData, "pos_y"));
                        cs.output.width = static_cast<float>(obs_data_get_double(outData, "width"));
                        cs.output.height = static_cast<float>(obs_data_get_double(outData, "height"));
                        cs.output.scale_x = static_cast<float>(obs_data_get_double(outData, "scale_x"));
                        cs.output.scale_y = static_cast<float>(obs_data_get_double(outData, "scale_y"));
                        if (cs.output.scale_x == 0.0f) cs.output.scale_x = 1.0f;
                        if (cs.output.scale_y == 0.0f) cs.output.scale_y = 1.0f;
                        cs.output.rotation = static_cast<float>(obs_data_get_double(outData, "rotation"));
                        cs.output.flip_h = obs_data_get_bool(outData, "flip_h");
                        cs.output.flip_v = obs_data_get_bool(outData, "flip_v");
                        cs.output.subdivision = static_cast<int>(obs_data_get_int(outData, "subdivision"));
                        if (cs.output.subdivision < 1) cs.output.subdivision = 1;
                        // Load X/Y subdivision (new in v0.1.8), fallback to legacy square value
                        cs.output.subdivisionX = static_cast<int>(obs_data_get_int(outData, "subdivision_x"));
                        cs.output.subdivisionY = static_cast<int>(obs_data_get_int(outData, "subdivision_y"));
                        if (cs.output.subdivisionX < 1) cs.output.subdivisionX = cs.output.subdivision;
                        if (cs.output.subdivisionY < 1) cs.output.subdivisionY = cs.output.subdivision;

                        obs_data_array_t* cornersArray = obs_data_get_array(outData, "corners");
                        if (cornersArray && obs_data_array_count(cornersArray) >= 4) {
                            for (size_t i = 0; i < 4; ++i) {
                                obs_data_t* ptData = obs_data_array_item(cornersArray, i);
                                if (ptData) {
                                    cs.output.corners[i].x = static_cast<float>(obs_data_get_double(ptData, "x"));
                                    cs.output.corners[i].y = static_cast<float>(obs_data_get_double(ptData, "y"));
                                    obs_data_release(ptData);
                                }
                            }
                        } else {
                            cs.output.ResetCorners(cs.output.width > 0 ? cs.output.width : 1920.0f,
                                                   cs.output.height > 0 ? cs.output.height : 1080.0f);
                        }
                        if (cornersArray) obs_data_array_release(cornersArray);

                        obs_data_array_t* gridArray = obs_data_get_array(outData, "grid_points");
                        if (gridArray && obs_data_array_count(gridArray) > 0) {
                            cs.output.grid_points.clear();
                            size_t gpCount = obs_data_array_count(gridArray);
                            for (size_t gi = 0; gi < gpCount; ++gi) {
                                obs_data_t* ptData = obs_data_array_item(gridArray, gi);
                                if (ptData) {
                                    Point2D p;
                                    p.x = static_cast<float>(obs_data_get_double(ptData, "x"));
                                    p.y = static_cast<float>(obs_data_get_double(ptData, "y"));
                                    cs.output.grid_points.push_back(p);
                                    obs_data_release(ptData);
                                }
                            }
                        }
                        if (gridArray) obs_data_array_release(gridArray);

                        // T4: keep grid_points consistent with the subdivision so the model
                        // is always authoritative. Otherwise the renderer repairs only its
                        // own snapshot copy and the fix never reaches the model/config.
                        {
                            int cols = cs.output.subdivisionX < 1 ? 1 : cs.output.subdivisionX;
                            int rows = cs.output.subdivisionY < 1 ? 1 : cs.output.subdivisionY;
                            int expected = (cols + 1) * (rows + 1);
                            if (static_cast<int>(cs.output.grid_points.size()) != expected) {
                                cs.output.RebuildGridPoints();
                            }
                        }
                        // Grid lama yang masih memakai posisi bilinear (default
                        // v0.3.6) dimigrasikan ke homografi supaya hasil subdivisi
                        // identik dengan render 1x1 (tidak geser / lonjong).
                        cs.output.MigrateGridToHomography();

                        obs_data_release(outData);
                    }

                    vc.sources.push_back(cs);
                    obs_data_release(sData);
                }
                obs_data_array_release(srcArray);
            }

            config.canvases.push_back(vc);
            obs_data_release(cData);
        }
        obs_data_array_release(canvasArray);
    }

    if (config.canvases.empty()) {
        config = CreateDefaultConfig();
    } else if (config.active_canvas_id.empty() && !config.canvases.empty()) {
        config.active_canvas_id = config.canvases[0].id;
    }

    return true;
}

std::string DisplaySerializer::SaveToJsonString(const DisplayConfig& config) {
    obs_data_t* data = SaveToObsData(config);
    const char* json = obs_data_get_json(data);
    std::string result = json ? json : "{}";
    obs_data_release(data);
    return result;
}

bool DisplaySerializer::LoadFromJsonString(DisplayConfig& config, const std::string& jsonStr) {
    obs_data_t* data = obs_data_create_from_json(jsonStr.c_str());
    if (!data) return false;
    bool ok = LoadFromObsData(config, data);
    obs_data_release(data);
    return ok;
}

bool DisplaySerializer::ExportToFile(const DisplayConfig& config, const std::string& filePath) {
    if (filePath.empty()) return false;

    // Ensure parent directory exists before safe file write
    size_t lastSlash = filePath.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
        std::string parentDir = filePath.substr(0, lastSlash);
        os_mkdirs(parentDir.c_str());
    }

    obs_data_t* data = SaveToObsData(config);
    bool ok = obs_data_save_json_safe(data, filePath.c_str(), "tmp", "bak");
    obs_data_release(data);
    return ok;
}

bool DisplaySerializer::ImportFromFile(DisplayConfig& config, const std::string& filePath) {
    obs_data_t* data = obs_data_create_from_json_file_safe(filePath.c_str(), "bak");
    if (!data) {
        data = obs_data_create_from_json_file(filePath.c_str());
    }
    if (!data) return false;
    bool ok = LoadFromObsData(config, data);
    obs_data_release(data);
    return ok;
}

DisplayConfig DisplaySerializer::CreateDefaultConfig(uint32_t /*defaultWidth*/, uint32_t /*defaultHeight*/) {
    DisplayConfig config;
    config.active_canvas_id = "";
    config.snapping_enabled = true;
    config.snap_distance = 10.0f;
    config.canvases.clear(); // Empty by default!
    return config;
}

} // namespace AeriaDisplay
