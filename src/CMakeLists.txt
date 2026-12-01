# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

# One library per bounded context and layer. Link dependencies point inwards only:
#   infrastructure -> application -> domain -> shared kernel
# so a forbidden dependency fails at link time. tests/architecture checks the includes.

find_package(Threads REQUIRED)

# pocketfft is header-only; vcpkg installs the header without a CMake package.
find_path(POCKETFFT_INCLUDE_DIR pocketfft_hdronly.h REQUIRED)

# FFmpeg: system packages via pkg-config on Linux, vcpkg on Windows. Linked dynamically.
add_library(ttrally_ffmpeg INTERFACE)
if(WIN32)
    find_package(FFMPEG REQUIRED)
    target_include_directories(ttrally_ffmpeg SYSTEM INTERFACE ${FFMPEG_INCLUDE_DIRS})
    target_link_directories(ttrally_ffmpeg INTERFACE ${FFMPEG_LIBRARY_DIRS})
    target_link_libraries(ttrally_ffmpeg INTERFACE ${FFMPEG_LIBRARIES})
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
        libavformat libavcodec libavfilter libavutil libswscale libswresample)
    target_link_libraries(ttrally_ffmpeg INTERFACE PkgConfig::FFMPEG)
endif()

# ttrally_layer(<name> SOURCES ... DEPENDS ... [PRIVATE_DEPENDS ...])
function(ttrally_layer name)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEPENDS;PRIVATE_DEPENDS" ${ARGN})
    add_library(${name} STATIC ${ARG_SOURCES})
    target_include_directories(${name} PUBLIC ${PROJECT_SOURCE_DIR}/src)
    target_link_libraries(${name} PUBLIC ${ARG_DEPENDS} PRIVATE ttrally_options ${ARG_PRIVATE_DEPENDS})
endfunction()

# Shared kernel and shared technical building blocks
ttrally_layer(ttrally_shared_kernel
    SOURCES shared/kernel/frame_timeline.cpp shared/kernel/version.cpp
    DEPENDS Threads::Threads)
target_compile_definitions(ttrally_shared_kernel PRIVATE TTRALLY_VERSION="${PROJECT_VERSION}")

ttrally_layer(ttrally_shared_io
    SOURCES
        shared/io/csv.cpp
        shared/io/file_cache.cpp
        shared/io/formatting.cpp
        shared/io/json.cpp
        shared/io/npy.cpp
    DEPENDS ttrally_shared_kernel)

# Media context (generic subdomain: reading video files)
ttrally_layer(ttrally_media_domain
    SOURCES media/domain/decode_backend.cpp
    DEPENDS ttrally_shared_kernel)

ttrally_layer(ttrally_media_application
    SOURCES media/application/frame_prefetcher.cpp media/application/list_decode_backends.cpp
    DEPENDS ttrally_media_domain)

ttrally_layer(ttrally_media_infrastructure
    SOURCES
        media/infrastructure/caching_media_reader.cpp
        media/infrastructure/ffmpeg_api.cpp
        media/infrastructure/ffmpeg_decode_backend_probe.cpp
        media/infrastructure/ffmpeg_frame_decoder.cpp
        media/infrastructure/ffmpeg_frame_sampler.cpp
        media/infrastructure/ffmpeg_gpu_scaler.cpp
        media/infrastructure/ffmpeg_logging.cpp
        media/infrastructure/ffmpeg_media_probe.cpp
        media/infrastructure/ffmpeg_media_reader.cpp
        media/infrastructure/ffmpeg_video_stream.cpp
        media/infrastructure/part_list.cpp
    DEPENDS ttrally_media_application ttrally_shared_io
    PRIVATE_DEPENDS ttrally_ffmpeg)

# Alignment context (core domain of phase 1)
ttrally_layer(ttrally_alignment_domain
    SOURCES
        alignment/domain/alignment_settings.cpp
        alignment/domain/audio_aligner.cpp
        alignment/domain/boundary_refinement.cpp
        alignment/domain/candidate_mapping.cpp
        alignment/domain/consistency_check.cpp
        alignment/domain/segmentation.cpp
        alignment/domain/visual_verification.cpp
        alignment/domain/window_search.cpp
    DEPENDS ttrally_shared_kernel ttrally_media_domain)

ttrally_layer(ttrally_alignment_application
    SOURCES alignment/application/align_videos.cpp
    DEPENDS ttrally_alignment_domain ttrally_media_application)

ttrally_layer(ttrally_alignment_infrastructure
    SOURCES
        alignment/infrastructure/csv_alignment_writer.cpp
        alignment/infrastructure/html_report_writer.cpp
        alignment/infrastructure/pocketfft_signal_matcher.cpp
    DEPENDS ttrally_alignment_application ttrally_shared_io)
target_include_directories(ttrally_alignment_infrastructure SYSTEM PRIVATE ${POCKETFFT_INCLUDE_DIR})

# Annotation context (phase 2: exact rally boundaries set by a person)
ttrally_layer(ttrally_annotation_domain
    SOURCES annotation/domain/annotation_sheet.cpp annotation/domain/review_plan.cpp
    DEPENDS ttrally_shared_kernel)

ttrally_layer(ttrally_annotation_application
    SOURCES annotation/application/annotation_session.cpp
            annotation/application/detection_review_source.cpp
    DEPENDS ttrally_annotation_domain)

ttrally_layer(ttrally_annotation_infrastructure
    SOURCES
        annotation/infrastructure/alignment_review_source.cpp
        annotation/infrastructure/csv_annotation_repository.cpp
        annotation/infrastructure/csv_review_state_store.cpp
        annotation/infrastructure/seeded_annotation_repository.cpp
    DEPENDS ttrally_annotation_application ttrally_shared_io)

# Features context (phase 3: per-frame image features for training and detection)
ttrally_layer(ttrally_features_domain
    SOURCES
        features/domain/execution_provider.cpp
        features/domain/model_input.cpp
        features/domain/sampling.cpp
    DEPENDS ttrally_shared_kernel ttrally_media_domain)

ttrally_layer(ttrally_features_application
    SOURCES features/application/extract_features.cpp
    DEPENDS ttrally_features_domain ttrally_media_application)

ttrally_layer(ttrally_features_infrastructure
    SOURCES features/infrastructure/npy_feature_store.cpp
    DEPENDS ttrally_features_application ttrally_shared_io)

# Detection context (phase 6: rallies of a new video from a trained detector)
ttrally_layer(ttrally_detection_domain
    SOURCES
        detection/domain/decoding.cpp
        detection/domain/evaluation.cpp
        detection/domain/frame_grid.cpp
        detection/domain/row_segment.cpp
    DEPENDS ttrally_shared_kernel)

ttrally_layer(ttrally_detection_application
    SOURCES detection/application/detect_rallies.cpp
    DEPENDS ttrally_detection_domain ttrally_features_application ttrally_annotation_application)

ttrally_layer(ttrally_detection_infrastructure
    SOURCES detection/infrastructure/csv_detection_output.cpp
    DEPENDS ttrally_detection_application ttrally_annotation_infrastructure ttrally_shared_io)

# Cutting context (phase 8: the video cut down to its rallies)
ttrally_layer(ttrally_cutting_domain
    SOURCES cutting/domain/cut_plan.cpp cutting/domain/resolution.cpp
        cutting/domain/color_match.cpp
        cutting/domain/white_balance.cpp
    DEPENDS ttrally_shared_kernel)

ttrally_layer(ttrally_cutting_application
    SOURCES
        cutting/application/cut_video.cpp
        cutting/application/section_planning.cpp
    DEPENDS ttrally_cutting_domain ttrally_media_application ttrally_annotation_application)

ttrally_layer(ttrally_cutting_infrastructure
    SOURCES
        cutting/infrastructure/csv_white_balance_store.cpp
        cutting/infrastructure/cut_list_choice.cpp
        cutting/infrastructure/encoder_probe.cpp
        cutting/infrastructure/ffmpeg_encoding.cpp
        cutting/infrastructure/parameter_sets.cpp
        cutting/infrastructure/rally_colors.cpp
        cutting/infrastructure/ffmpeg_video_cutter.cpp
        cutting/infrastructure/mp4_repair.cpp
    DEPENDS ttrally_cutting_application ttrally_media_infrastructure
        ttrally_annotation_infrastructure ttrally_ffmpeg)

# Proxy context (small copies of the originals for smooth scrubbing in the annotation window)
ttrally_layer(ttrally_proxy_application
    SOURCES proxy/application/make_proxy.cpp
    DEPENDS ttrally_media_application)

ttrally_layer(ttrally_proxy_infrastructure
    SOURCES proxy/infrastructure/ffmpeg_proxy_writer.cpp
    DEPENDS ttrally_proxy_application ttrally_cutting_infrastructure ttrally_ffmpeg)

# Shots context (rallies of videos someone else already cut, from their hard cuts)
ttrally_layer(ttrally_shots_domain
    SOURCES shots/domain/hard_cuts.cpp)

ttrally_layer(ttrally_shots_application
    SOURCES shots/application/find_cut_rallies.cpp
    DEPENDS ttrally_shots_domain ttrally_media_application)

ttrally_layer(ttrally_shots_infrastructure
    SOURCES shots/infrastructure/csv_shot_files.cpp
    DEPENDS ttrally_shots_application ttrally_annotation_infrastructure ttrally_shared_io)

# Highlights context (highlight videos of a game or a match day)
find_package(Stb REQUIRED)
find_package(NanoSVG CONFIG REQUIRED)

ttrally_layer(ttrally_highlights_domain
    SOURCES
        highlights/domain/highlight_order.cpp
        highlights/domain/highlight_selection.cpp
        highlights/domain/title.cpp)

ttrally_layer(ttrally_highlights_application
    SOURCES
        highlights/application/game_highlights.cpp
        highlights/application/highlight_length.cpp
        highlights/application/make_highlight_video.cpp
    DEPENDS ttrally_highlights_domain ttrally_cutting_application ttrally_media_application)

ttrally_layer(ttrally_highlights_infrastructure
    SOURCES
        highlights/infrastructure/csv_highlight_store.cpp
        highlights/infrastructure/cut_list_rally_source.cpp
        highlights/infrastructure/ffmpeg_highlight_renderer.cpp
        highlights/infrastructure/ffmpeg_playback_source.cpp
        highlights/infrastructure/system_title_fonts.cpp
        highlights/infrastructure/title_painter.cpp
        highlights/infrastructure/backdrop_shapes.cpp
        highlights/infrastructure/svg_shape.cpp
        highlights/infrastructure/title_composer.cpp
    DEPENDS
        ttrally_highlights_application ttrally_cutting_infrastructure
        ttrally_annotation_infrastructure ttrally_shots_infrastructure ttrally_shared_io)
target_include_directories(ttrally_highlights_infrastructure SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
target_link_libraries(ttrally_highlights_infrastructure PRIVATE NanoSVG::nanosvgrast)

# Launcher context (the window that runs the commands)
ttrally_layer(ttrally_launcher_domain
    SOURCES
        launcher/domain/batch.cpp
        launcher/domain/command_form.cpp
        launcher/domain/forms.cpp
        launcher/domain/matches.cpp
        launcher/domain/scenes.cpp
        launcher/domain/video_id.cpp)

ttrally_layer(ttrally_launcher_application
    SOURCES
        launcher/application/detect_scenes.cpp
        launcher/application/launcher_session.cpp
    DEPENDS ttrally_launcher_domain ttrally_media_domain ttrally_shots_application
        ttrally_shared_kernel)

ttrally_layer(ttrally_launcher_infrastructure
    SOURCES
        launcher/infrastructure/csv_form_memory.cpp
        launcher/infrastructure/csv_match_store.cpp
        launcher/infrastructure/csv_pre_cut_store.cpp
        launcher/infrastructure/csv_scene_store.cpp
        launcher/infrastructure/ffmpeg_video_preview.cpp
        launcher/infrastructure/library_scanner.cpp
        launcher/infrastructure/subprocess_runner.cpp
    DEPENDS
        ttrally_launcher_application ttrally_annotation_infrastructure ttrally_media_infrastructure
        ttrally_shots_infrastructure ttrally_shared_io
    PRIVATE_DEPENDS ttrally_ffmpeg)

# ONNX Runtime (prebuilt, never downloaded by the build). Default: external/onnxruntime (own
# build with WebGPU), else external/onnxruntime-cpu (official CPU release).
set(TTRALLY_ORT_ROOT "" CACHE PATH "ONNX Runtime directory with include/ and lib/")
set(ort_roots ${TTRALLY_ORT_ROOT})
if(NOT TTRALLY_ORT_ROOT)
    set(ort_roots ${PROJECT_SOURCE_DIR}/external/onnxruntime ${PROJECT_SOURCE_DIR}/external/onnxruntime-cpu)
endif()
# Search again on every configure, so a newly installed ONNX Runtime replaces the cached one
unset(ORT_INCLUDE_DIR CACHE)
unset(ORT_LIBRARY CACHE)
foreach(root IN LISTS ort_roots)
    find_path(ORT_INCLUDE_DIR onnxruntime_cxx_api.h
        PATHS ${root}/include ${root}/include/onnxruntime NO_DEFAULT_PATH)
    find_library(ORT_LIBRARY onnxruntime PATHS ${root}/lib ${root}/lib64 NO_DEFAULT_PATH)
    if(ORT_INCLUDE_DIR AND ORT_LIBRARY)
        break()
    endif()
    unset(ORT_INCLUDE_DIR CACHE)
    unset(ORT_LIBRARY CACHE)
endforeach()
if(ORT_INCLUDE_DIR AND ORT_LIBRARY)
    message(STATUS "ONNX Runtime: ${ORT_LIBRARY}")
    set(TTRALLY_HAS_ORT ON PARENT_SCOPE)
    set(TTRALLY_HAS_ORT ON)
    add_library(ttrally_onnxruntime INTERFACE)
    target_include_directories(ttrally_onnxruntime SYSTEM INTERFACE ${ORT_INCLUDE_DIR})
    target_link_libraries(ttrally_onnxruntime INTERFACE ${ORT_LIBRARY})
    ttrally_layer(ttrally_features_onnx
        SOURCES features/infrastructure/onnx_image_embedder.cpp
        DEPENDS ttrally_features_application ttrally_shared_io ttrally_onnxruntime)
    ttrally_layer(ttrally_detection_onnx
        SOURCES detection/infrastructure/onnx_rally_detector.cpp
        DEPENDS ttrally_detection_application ttrally_shared_io ttrally_onnxruntime)
else()
    message(STATUS "ONNX Runtime not found: `ttrally features` and `ttrally detect` are not built "
                   "(set TTRALLY_ORT_ROOT)")
    set(TTRALLY_HAS_ORT OFF PARENT_SCOPE)
endif()

# Annotation GUI (presentation layer, Dear ImGui + SDL3)
if(TTRALLY_BUILD_GUI)
    find_package(SDL3 CONFIG REQUIRED)
    find_package(imgui CONFIG REQUIRED)
    add_library(ttrally_gui STATIC
        gui/annotator_app.cpp
        gui/frame_texture.cpp
        gui/gui_context.cpp
        gui/highlights_panel.cpp
        gui/launcher_app.cpp
        gui/timeline_view.cpp
        gui/white_balance_panel.cpp)
    target_include_directories(ttrally_gui PUBLIC ${PROJECT_SOURCE_DIR}/src)
    target_link_libraries(ttrally_gui
        PUBLIC ttrally_annotation_application ttrally_media_application
               ttrally_launcher_application ttrally_highlights_application
        PRIVATE ttrally_options SDL3::SDL3 imgui::imgui)
endif()

# Command-line interface: composition root
find_package(CLI11 CONFIG REQUIRED)
add_executable(ttrally
    cli/align_command.cpp
    cli/cut_command.cpp
    cli/devices_command.cpp
    cli/highlights_command.cpp
    cli/main.cpp
    cli/proxy_command.cpp
    cli/repair_mp4_command.cpp
    cli/shots_command.cpp)
target_link_libraries(ttrally PRIVATE
    ttrally_options
    ttrally_alignment_infrastructure
    ttrally_annotation_infrastructure
    ttrally_cutting_infrastructure
    ttrally_highlights_infrastructure
    ttrally_media_infrastructure
    ttrally_proxy_infrastructure
    ttrally_shots_infrastructure
    CLI11::CLI11)
if(TTRALLY_HAS_ORT)
    target_sources(ttrally PRIVATE cli/detect_command.cpp cli/features_command.cpp)
    target_compile_definitions(ttrally PRIVATE TTRALLY_WITH_ORT)
    target_link_libraries(ttrally PRIVATE
        ttrally_features_onnx ttrally_features_infrastructure
        ttrally_detection_onnx ttrally_detection_infrastructure)
endif()
if(TTRALLY_BUILD_GUI)
    target_sources(ttrally PRIVATE cli/annotate_command.cpp cli/gui_command.cpp)
    target_compile_definitions(ttrally PRIVATE TTRALLY_WITH_GUI)
    target_link_libraries(ttrally PRIVATE
        ttrally_gui ttrally_annotation_infrastructure ttrally_launcher_infrastructure)
endif()
