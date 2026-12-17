set(TileEngineSrc
"${CMAKE_CURRENT_SOURCE_DIR}/Ambient Control.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Buildings.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/environment.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Exit Grids.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Explosion Control.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Fog Of War.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/GltfSoldier.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Interactive Tiles.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Isometric Utils.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/LightEffects.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/lighting.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Map Edgepoints.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/overhead map.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/phys math.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/physics.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/pits.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Radar Screen.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Render Dirty.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Render Fun.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Render Z.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/renderworld.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/SaveLoadMap.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Shade Table Util.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Simple Render Utils.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Smell.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/SmokeEffects.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/structure.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/sysutil.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Tactical Placement GUI.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Tile Animation.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Tile Cache.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/Tile Surface.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/TileDat.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/tiledef.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/WorldDat.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/worlddef.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/worldman.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/XML_ExplosionData.cpp"
PARENT_SCOPE)

# Generate once for all game/editor targets. FXC emits Shader Model 5 DXBC
# arrays directly, so the game needs neither a compiler DLL nor loose shaders.
get_filename_component(_sdk_bin "${CMAKE_RC_COMPILER}" DIRECTORY)
find_program(JA2_FXC NAMES fxc.exe fxc
  HINTS "${_sdk_bin}" "$ENV{WindowsSdkVerBinPath}x64" "$ENV{WindowsSdkVerBinPath}x86"
  DOC "Windows SDK FXC shader compiler" REQUIRED)

set(_source "${CMAKE_CURRENT_SOURCE_DIR}/GltfSpriteShader.hlsl")
set(_headers)
foreach(entry IN ITEMS VS PS DepthPS SkinCS BoundsCS PackCS)
  set(defines)
  if(entry STREQUAL "VS")
    set(profile vs_5_0)
  elseif(entry MATCHES "PS$")
    set(profile ps_5_0)
  else()
    set(profile cs_5_0)
    if(entry STREQUAL "SkinCS")
      set(defines /DSKIN_COMPUTE=1)
    else()
      set(defines /DPOST_COMPUTE=1)
    endif()
  endif()
  set(header "${CMAKE_CURRENT_BINARY_DIR}/Gltf${entry}.h")
  add_custom_command(
    OUTPUT "${header}"
    COMMAND "${JA2_FXC}" /nologo /Ges /T ${profile} /E ${entry} ${defines}
            /Vn Gltf${entry} /Fh "${header}" "${_source}"
    DEPENDS "${_source}" "${JA2_FXC}"
    COMMENT "Compiling glTF shader ${entry} (${profile})"
    VERBATIM)
  list(APPEND _headers "${header}")
endforeach()
add_custom_target(GltfShaders DEPENDS ${_headers})
