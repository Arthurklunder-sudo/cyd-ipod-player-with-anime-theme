# NekoPod

Een anime-geïnspireerde iPod-achtige muziekspeler voor de ESP32-2432S028R met twee USB-poorten (CYD 2USB).

## Webinstaller

Open de [webinstaller](https://arthurklunder-sudo.github.io/cyd-ipod-player-with-anime-theme/) in Chrome of Edge op een computer. Sluit de CYD aan met een USB-kabel die data ondersteunt. Installeren kan bestaande gegevens op de ESP32 wissen.

Kalibreer bij de eerste start de drie kruisen. Zet MP3- of PCM WAV-bestanden op een FAT32-microSD in de hoofdmap of in `/Music`. De speler ondersteunt maximaal 80 bestanden. De webinstaller biedt ook een originele demomelodie aan.

## Bediening

- **Speler** biedt afspelen, pauzeren, vorige en volgende track.
- **Muziek** toont de bestanden en laat je een track kiezen.
- **Instell.** bevat volume, schermkalibratie en opnieuw lezen van de kaart.

De firmware gebruikt de ingebouwde DAC op GPIO26 voor de luidsprekeruitgang van de gebruikelijke CYD 2USB. Gebruik een geschikte luidspreker op de daarvoor bedoelde aansluiting. Controleer de specificaties van je bord voordat je iets aansluit.

## Bouwen

Installeer PlatformIO en voer `pio run -e cyd2usb` uit. De GitHub-workflow bouwt de firmware, maakt een gecombineerd flashbestand en publiceert de webinstaller via GitHub Pages. Stel bij Settings → Pages → Build and deployment de bron in op GitHub Actions.

De standaardconfiguratie gebruikt ST7789 en resistieve XPT2046-touch. Sommige 2USB-borden hebben een ILI9341. Voor die variant vervang je in `platformio.ini` de driverflag door `-DILI9341_2_DRIVER=1` en pas je de inversie zo nodig aan. De hardware is nog niet op een fysiek bord getest.

De interface en het personage zijn oorspronkelijk voor dit project getekend. Muziek die je zelf toevoegt blijft op de SD-kaart.
