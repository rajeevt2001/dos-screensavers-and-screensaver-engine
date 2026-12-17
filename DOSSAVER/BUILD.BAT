@echo off
rem Builds all programs into BIN\ with Turbo C++ 3.0.
rem Set TC to the Turbo C folder first if it is not C:\TC (SET TC=D:\TC).
if "%TC%"=="" set TC=C:\TC
set TCI=-I%TC%\INCLUDE
set TCL=-L%TC%\LIB
set PATH=%TC%\BIN;%PATH%
if not exist BIN\NUL md BIN

echo SSENGINE.COM (tiny model, resident engine)
cd SSENGINE
%TC%\BIN\TCC -c -mt %TCI% SSENGINE.C
%TC%\BIN\TLINK /t /x %TC%\LIB\C0T SSENGINE,..\BIN\SSENGINE.COM,,%TC%\LIB\CS
echo SSSET.EXE (engine main screen)
%TC%\BIN\TCC -ms -O %TCI% %TCL% -e..\BIN\SSSET.EXE SSSET.C
cd ..\MATRIX
echo MATRIX.EXE
%TC%\BIN\TCC -ms -O %TCI% %TCL% -e..\BIN\MATRIX.EXE MATRIX.C GFX.C
cd ..\BUBBLES
echo BUBBLES.EXE
rem The file list is near DOS's 127-character limit: paths go in TURBOC.CFG.
echo %TCI% %TCL% > TURBOC.CFG
TCC -ms -O -e..\BIN\BUBBLES.EXE SAVER.C CONFIG.C SETTINGS.C TEXTCAP.C RENDER.C BUBBLES.C SPRITES.C GFXMODE.C
del TURBOC.CFG
cd ..
echo FIREWORK.EXE
%TC%\BIN\TCC -ms -O -IMATRIX %TCI% %TCL% -eBIN\FIREWORK.EXE FIREWORK.C MATRIX\GFX.C
echo CLRCIRCL.EXE
%TC%\BIN\TCC -ms -O %TCI% %TCL% -eBIN\CLRCIRCL.EXE CLRCIRCL.C

del *.OBJ
del SSENGINE\*.OBJ
del MATRIX\*.OBJ
del BUBBLES\*.OBJ
copy SSENGINE\README.TXT BIN > NUL
echo Done: programs are in BIN\
