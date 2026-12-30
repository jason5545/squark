@echo off
rem Run in a test directory with d3d12test.exe and DXC on PATH.
d3d12test.exe --hlsl > test.hlsl || exit /b 1
for %%i in (vs_point vs_cp) do (
    dxc -T vs_6_0 -E %%i -Fo %%i.dxil test.hlsl || exit /b 1
)
dxc -T gs_6_0 -E gs_quad -Fo gs_quad.dxil test.hlsl || exit /b 1
for %%i in (ps hs ds) do (
    dxc -T %%i_6_0 -E %%i_main -Fo %%i_main.dxil test.hlsl || exit /b 1
)
