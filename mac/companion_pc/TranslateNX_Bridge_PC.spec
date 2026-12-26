# -*- mode: python ; coding: utf-8 -*-
import re
import sys

from PyInstaller.utils.hooks import collect_all

MAC = sys.platform == 'darwin'
with open('app_gui.py', encoding='utf-8') as f:
    VERSION = re.search(r'APP_VERSION = "([\d.]+)"', f.read()).group(1)

if MAC:
    version_info = None
else:
    # Dosya özelliklerinde görünen ad ve sürüm
    from PyInstaller.utils.win32.versioninfo import (
        FixedFileInfo, StringFileInfo, StringStruct, StringTable, VarFileInfo, VarStruct, VSVersionInfo)
    _nums = tuple(int(n) for n in VERSION.split('.')) + (0,)
    version_info = VSVersionInfo(
        ffi=FixedFileInfo(filevers=_nums, prodvers=_nums),
        kids=[
            StringFileInfo([StringTable('040904B0', [
                StringStruct('CompanyName', 'SertAy'), StringStruct('FileDescription', 'TranslateNX'),
                StringStruct('FileVersion', VERSION), StringStruct('ProductName', 'TranslateNX'),
                StringStruct('ProductVersion', VERSION), StringStruct('OriginalFilename', 'TranslateNX.exe'),
            ])]),
            VarFileInfo([VarStruct('Translation', [1033, 1200])]),
        ])

# Arayüz önce derlenmiş olmalı: cd ui && npm ci && npm run build
datas = [('ui/dist', 'ui/dist'), ('icon.ico', '.'), ('i18n', 'i18n')]
binaries = []
hiddenimports = ['rapidocr', 'onnxruntime', 'ctranslate2', 'sentencepiece', 'cv2', 'yaml', 'colorlog', 'PIL']
tmp_ret = collect_all('rapidocr')
datas += tmp_ret[0]; binaries += tmp_ret[1]; hiddenimports += tmp_ret[2]
tmp_ret = collect_all('onnxruntime')
datas += tmp_ret[0]; binaries += tmp_ret[1]; hiddenimports += tmp_ret[2]
tmp_ret = collect_all('ctranslate2')
datas += tmp_ret[0]; binaries += tmp_ret[1]; hiddenimports += tmp_ret[2]
tmp_ret = collect_all('sentencepiece')
datas += tmp_ret[0]; binaries += tmp_ret[1]; hiddenimports += tmp_ret[2]
tmp_ret = collect_all('pyclipper')
datas += tmp_ret[0]; binaries += tmp_ret[1]; hiddenimports += tmp_ret[2]
tmp_ret = collect_all('shapely')
datas += tmp_ret[0]; binaries += tmp_ret[1]; hiddenimports += tmp_ret[2]
tmp_ret = collect_all('omegaconf')
datas += tmp_ret[0]; binaries += tmp_ret[1]; hiddenimports += tmp_ret[2]


a = Analysis(
    ['app_gui.py'],
    pathex=[],
    binaries=binaries,
    datas=datas,
    hiddenimports=hiddenimports,
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=['matplotlib', 'scipy', 'pytest', 'IPython', 'tkinter', 'customtkinter'],
    noarchive=False,
    optimize=0,
)
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    [],
    exclude_binaries=True,
    name='TranslateNX',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=not MAC,
    console=False,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
    icon=['icon.icns' if MAC else 'icon.ico'],
    version=version_info,
)
coll = COLLECT(
    exe,
    a.binaries,
    a.datas,
    strip=False,
    upx=not MAC,
    upx_exclude=[],
    name='TranslateNX',
)
if MAC:
    app = BUNDLE(
        coll,
        name='TranslateNX.app',
        icon='icon.icns',
        bundle_identifier='com.sertay.translatenx',
        version=VERSION,
        info_plist={
            'CFBundleVersion': VERSION,
            'LSMinimumSystemVersion': '14.0',  # onnxruntime
            'LSApplicationCategoryType': 'public.app-category.utilities',
            'NSHighResolutionCapable': True,
            'NSLocalNetworkUsageDescription': 'TranslateNX talks to your Nintendo Switch on the same Wi-Fi.',
        },
    )
