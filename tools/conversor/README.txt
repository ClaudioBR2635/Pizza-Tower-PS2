PIZZA TOWER FOR PS3
===================

This package does NOT contain the game. It has:
  - ptrun.pkg ................. the program that runs Pizza Tower on the PS3 (HEN or CFW)
  - ConversorPizzaTowerPS3\ ... a Windows program that prepares the game data from
                                 YOUR copy of Pizza Tower (Steam)

You need to own Pizza Tower on Steam, installed on your PC.


HOW TO INSTALL (3 steps)
------------------------
1. On the PC: plug in a FAT32 USB drive with 1 GB free and open
   ConversorPizzaTowerPS3\ConversorPizzaTowerPS3.exe -> click "Convert".
   It takes 40 to 60 minutes. At the end it asks to copy to the USB drive: say Yes.
   (Windows may warn that the program is unknown: "More info" -> "Run anyway".)

2. On the PS3: install ptrun.pkg with the HEN/CFW Package Manager
   (copy ptrun.pkg to the same USB drive).

3. Plug the USB drive into the PS3 and open "Pizza Tower" from the XMB. The first time it
   copies the data to the HDD by itself (a few minutes, with a progress bar). Done: after
   that the USB drive can be removed.

Saves go to the PS3 "Saved Data Utility" and are kept when you update.

When a new version of the data comes out, just repeat step 1 and open the game with the
USB drive plugged in: it notices and updates the copy on the HDD.


IMPORTING YOUR PC SAVE
----------------------
1. On the PC, open %LOCALAPPDATA%\PizzaTower_GM2 (paste it in the Explorer address bar).
2. Copy its contents (saveData.ini and the "saves" folder) into a folder named PizzaTowerSave
   in the root of a FAT32 USB drive.
3. Plug the USB drive into the PS3 and open the game: the save is imported, and the folder is
   renamed to PizzaTowerSave_importado so it isn't imported again. This replaces the PS3 save.


TROUBLESHOOTING
---------------
  - The converter didn't find the game: click "Browse..." and choose the Pizza Tower folder
    (on Steam: right-click the game -> Manage -> Browse local files).
  - The USB drive isn't offered for copying: it must be FAT32 (the PS3 only reads FAT32).
  - The PS3 shows the data selection screen: it didn't find PizzaTower-PS3.zip in the root
    of the USB drive or on the HDD. Browse to it and press X.
    Holding SELECT while opening the game also shows this screen.
  - Red screen on the PS3 = error. The reason is in
    /dev_hdd0/game/PZTW00001/USRDIR/runtime.log
  - On the PC, the conversion log is conversor.log, next to the .zip.

PizzaTower-PS3.zip has the data of YOUR game: it is for your own use only.
Pizza Tower belongs to its respective owners; this project is not affiliated with them.
