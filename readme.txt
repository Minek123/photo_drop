=====================================================================
  Photos to PC  (photo_drop)
  Copies photos and videos from an Android phone to a Windows PC,
  over your home wifi, with one tap.

  by Minek and Claude, December 2026
  https://www.minek.com/android_photo_drop/
=====================================================================


WHAT IS IT
----------

  * No ads.
  * No telemetry, no tracking, no spying of any kind.
  * No external servers: it talks only to your own PC.

Two small programs that work together:

  photos_to_pc.apk   the app on the phone (20 KB)
  photo_drop.exe     the receiver on the PC, a Windows service (36 KB)

You tap the "Photos to PC" icon on the phone. The app finds the PC,
asks it which pictures and videos it doesn't have yet, and sends
only those. They appear in a normal folder on the PC:

  c:\phone_photos\
      my_phone\
          20261216_143012.jpg
          20261216_143055.mp4
      wife_phone\
          IMG_20261216_101501.jpg


WHY IS IT NEEDED
----------------

Getting photos from your own phone to your own PC, a few meters away,
is more work than it should be:

  - A USB cable means finding the cable, unlocking the phone, choosing
    "File transfer", waiting for Explorer to list the folder, and then
    remembering which photos you already copied last time.
  - Cloud services upload your private photos to another company, over
    the internet, and often want an account or a monthly payment.
  - Email and messengers make the photos smaller and have size limits.
  - Most "wifi transfer" apps have ads, accounts, or ask you to select
    the files by hand every time.

Photos to PC does one job. No account, no cloud, no ads, no internet
connection, no selecting of files. Tap the icon, and the new photos
are on the PC, as the original files.


HOW IT WORKS
------------

  1. You tap the icon. The app sends a short question to the local
     network: "where is photo_drop?". The PC answers, so you don't
     have to know its IP address.

  2. The phone and the PC prove to each other that they know the same
     key (HMAC-SHA256, challenge and response). The key itself is
     never sent. A phone that is not in the PC's settings is refused.

  3. The app lists the files in DCIM/Camera, in the phone's memory and
     on the memory card. For each file it asks the PC: do you have it?

  4. Only the missing files are sent. Each one goes into a temporary
     file on the PC, and its contents are checked when it has arrived.
     Only then does it get its real name.

  5. The PC writes the file into a list for that phone. Next time it
     is skipped, even if you have moved it to another folder or
     deleted it on the PC.

The rules it follows:

  - It only copies. Nothing is ever deleted from the phone.
  - A file on the PC is never overwritten. A different file with the
     same name is saved as "name (2).jpg".
  - If the wifi drops in the middle of a big video, the next tap
     continues where it stopped.
  - The date of each file is kept.


WHAT YOU NEED
-------------

  - An Android phone with Android 10 or newer
  - A PC with 64-bit Windows 7 SP1 or newer. Tested on Windows 10.
    On Windows 7 you also need update KB2999226 and PowerShell 3 or
    newer, and if the firewall is on, allow photo_drop.exe in it
    yourself.
  - Both on the same home network (the PC can be on a cable)


HOW TO SET IT UP (about 5 minutes)
----------------------------------

On the PC:

  1. Unpack the zip so that you have a folder  C:\photo_drop
     (Don't leave it in Downloads or on the Desktop: the service runs
     under its own account and can't read your personal folders.)

  2. Open  C:\photo_drop\photo_drop.cfg  in Notepad. On the line
     "folder =" write where you want the photos, for example
         folder = d:\phone_photos
     Save the file.

  3. Double-click  C:\photo_drop\install.cmd  and answer Yes when
     Windows asks for administrator rights. It installs the service
     "photo_drop", which starts with Windows. The window should say:
         OK. photo_drop is running.
     The same text is saved in  C:\photo_drop\install_log.txt
     You don't have to change any firewall settings: if Windows
     Firewall is on, the installer allows photo_drop through it, for
     your local network only.

On the phone:

  4. Get the app. The easy way: open the phone's browser and type
         http://IP-OF-YOUR-PC:8737/
     for example  http://192.168.1.20:8737/
     The PC sends photos_to_pc.apk. Open it and install it. Android
     will ask you to allow installing apps from the browser, because
     the app is not from the Play Store.
     (You can also download the apk from the web page, or copy it to
     the phone any other way.)

  5. Open "Photos to PC". Allow access to ALL photos and videos, and
     to photo locations. (Without the location permission, Android
     removes the GPS position from the photos it gives to an app.)

  6. Tap Setup. You will see three lines like these:
         [phone my_phone]
         id  = 7f3a91c2
         key = k9xp2mq8vr4tn6wd

On the PC again:

  7. Add those three lines, with your phone's own id and key, at the
     end of  C:\photo_drop\photo_drop.cfg  and save. Change my_phone
     to any name you like: it becomes the name of the subfolder.
     No restart is needed.

  8. On the phone tap "Send again". Done. From now on, tapping the
     icon is all you do.

Another phone: repeat steps 4 to 8. Each phone gets its own section
in photo_drop.cfg and its own subfolder.

This is how the whole photo_drop.cfg looks with two phones
(example ids and keys):

    ; photo_drop settings. Changes are picked up by themselves, no restart needed.
    ; (One exception: after changing "folder", double-click install.cmd again,
    ;  so the service gets permission to write in the new folder.)

    listen_ip   = 0.0.0.0          ; all, or one address like 192.168.1.20
    port        = 8737             ; the phone app looks for 8737
    folder      = d:\phone_photos  ; where the photos will go
    split_month = no               ; yes = my_phone\2026_12\

    ; One section per phone. The id and key come from the app, Setup.
    ; The name after "phone" is the subfolder for that phone.

    [phone my_phone]
    id  = 7f3a91c2
    key = k9xp2mq8vr4tn6wd

    [phone wife_phone]
    id  = b04e5d17
    key = hs3nw7yb2cd5fzqa


SETTINGS  (photo_drop.cfg)
--------------------------

  listen_ip   = 0.0.0.0         all addresses, or one address of the PC
  port        = 8737            the app looks for 8737
  folder      = c:\phone_photos where the photos go. After changing
                                it, run install.cmd again, so the
                                service may write in the new folder.
  split_month = no              yes = one more subfolder per month,
                                for example my_phone\2026_12\

  [phone my_phone]              one section per phone, up to 32
  id  = ...                     from the app, Setup
  key = ...                     from the app, Setup


IF SOMETHING DOESN'T WORK
-------------------------

First look at the end of  photo_drop.log , next to photo_drop.exe.
It says who connected, what was saved and who was refused.

  "Can't find the PC"
      Is the phone on your home wifi (not mobile data, not the guest
      network)? Is the service running? If you turned Windows Firewall
      on after installing, run install.cmd again. If you use another
      firewall program, allow photo_drop.exe in it (port 8737, TCP and
      UDP). Some routers don't pass the search question between wifi
      and cable: then tap Setup, type the PC's IP address in the
      address field, and tap "Save address and send".

  "this phone is not in photo_drop.cfg on the PC"
  "wrong key for this phone in photo_drop.cfg"
      Compare id and key in the cfg with what Setup shows on the phone.

  "the PC cannot write to the folder"
      Run install.cmd again. It gives the service access to the folder
      that is in the cfg.

  "I need access to ALL photos and videos"
      Tap Setup, then Android permissions, and allow it there. "Allow
      selected photos" is not enough.

  A photo you deleted on the PC doesn't come again
      That is on purpose. To receive everything from a phone again,
      delete  state\my_phone.txt  (with your phone's name).

To test without installing a service, run in a command window:
      photo_drop.exe console


GOOD TO KNOW
------------

  - No ads, no telemetry, no tracking, no spying. The app talks only
    to your own PC, and the PC program never connects anywhere by
    itself. Nothing is sent to us or to anybody else. You don't have
    to believe us: the source code is included. (Android lists the
    app as using the network, because it needs that to reach your PC.)
  - For your home network only. Transfers are signed, but NOT
    encrypted: somebody who can listen to your network can see the
    photos. Never forward port 8737 from the internet.
  - It sends what is in DCIM/Camera. Screenshots, downloads and
    pictures from messengers are in other folders and are not sent.
  - While it is sending, leave the app open.
  - Tested with an LG V60 and Windows 10. It is a small home-made
    program: keep your normal backups.


REMOVING IT
-----------

On the PC double-click  uninstall.cmd , then delete the folder
C:\photo_drop. The firewall rule, if one was added, is removed too.
Your photos are not touched. On the phone, uninstall the app like any
other app.


SOURCE CODE
-----------

All of it is in the src folder.

  src\photo_drop.c     the PC program, one C file, no libraries
  src\build.cmd        builds it with GCC (MinGW-w64)
  src\build_bc45.cmd   builds it with Borland C++ 4.5 from 1995, too
  src\bc45_compat.h    what that old compiler needs
  src\install.ps1      installs and removes the service
  src\app\             the Android app, two Java files
  src\build_app.ps1    builds the apk without Android Studio or Gradle.
                       Needs a JDK 17, Android build-tools and
                       android.jar; change the paths at the top of the
                       script to yours. It makes a new signing key on
                       the first run.

From a source checkout, run src\build.cmd and src\build_app.ps1,
then copy photo_drop.cfg.example to photo_drop.cfg before setup.
The Android build prompts for the keystore password. For unattended
builds, set PHOTO_DROP_KEYSTORE_PASSWORD in the build environment.

An apk you build yourself has a different signature from ours, so
uninstall our app from the phone before installing yours.

The network protocol is described at the top of src\photo_drop.c .
