# AndyPop 4.0

**Français** · [English](#english)

<p align="center"><a href="andypop-menus.webp"><img src="andypop-menus.webp" alt="AndyPop 4.0 – interface and menus" width="900"></a></p>

AndyPop est un programme graphique GTK+3 pour le travail graphique de tous les jours : retouche et correction des couleurs, compositions à calques, affiches avec texte, animations simples (GIF, WebP, MP4, WebM), export CMJN et PDF pour l'impression (PDF écran, PDF/X-4 ou PDF/X-1a, une page par calque si besoin).

Il ne cherche pas à égaler GIMP ou Krita là où ils excellent, mais il fait beaucoup, vite, avec des effets graphiques qui n'ont besoin d'aucune bibliothèque externe, et il tourne bien sous GNU/Linux, y compris sur du matériel ancien. Hérité de mtPaint, il sait toujours éditer pixel par pixel des images à palette indexée ou RVB 24 bits, ce qui en fait aussi un bon outil de pixel art.

AndyPop lit aussi les fichiers Photoshop (.psd) et GIMP (.xcf), en import seulement.

- Site : <https://andypop.org>
- Nouveautés par rapport à mtPaint : voir le fichier [`NEWS`](NEWS)

## Installation

**Ubuntu 24.04** : téléchargez le fichier dont le nom contient `ubuntu2404` dans l'onglet [Releases](../../releases), puis :

```
sudo apt install ./andypop_*ubuntu2404*.deb
```

**Debian testing** : téléchargez le fichier dont le nom contient `testing` (paquet fabriqué en décembre 2026 ; Debian testing évolue, il peut cesser de s'installer plus tard), puis :

```
sudo apt install ./andypop_*testing*.deb
```

Les deux paquets ne sont pas interchangeables : ils dépendent de versions de bibliothèques différentes.

**Depuis les sources** (GTK+3, libpng et zlib sont nécessaires ; libjpeg, libtiff, libwebp, etc. pour les formats correspondants ; gettext pour les traductions) :

```
sh ./configure
make
sudo make install
```

Pour GTK+2 : `sh ./configure gtk2`. Le script `make-deb.sh` (à lancer avec `bash make-deb.sh`) construit un paquet Debian.

## Origine et remerciements

AndyPop est un fork de **mtPaint 3.50.14 / 3.51**, créé par **Mark Tyler** et maintenu par **Dmitry Groshev**. Un grand merci à eux, ainsi qu'à toutes les personnes citées dans la fenêtre « Crédits » du programme : contributeurs, auteurs des moteurs repris (Andras Horvath pour aaRGB, Xiaolin Wu pour la quantification) et traducteurs.

AndyPop 4.0 est développé et maintenu par **V. Copovi**, avec l'aide de **Claude** (Anthropic), assistant de programmation par IA, au fil de plusieurs centaines d'itérations.

## Licence

GNU General Public License, version 3 ou ultérieure. Voir le fichier [`LICENSE`](LICENSE). Le programme est distribué sans aucune garantie.

---

<a id="english"></a>

# AndyPop 4.0 (English)

[Français](#andypop-40) · **English**

<p align="center"><a href="andypop-menus.webp"><img src="andypop-menus.webp" alt="AndyPop 4.0 – interface and menus" width="900"></a></p>

AndyPop is a GTK+3 graphics program for everyday graphic work: retouching and colour correction, compositions with layers, posters with text, simple animations (GIF, WebP, MP4, WebM), and CMYK and PDF export for a "Print" workflow (PDF for screen, or PDF/X-4 and PDF/X-1a for print, one page per layer if wanted).

It does not try to match GIMP or Krita where they excel, but it does a lot, quickly, with graphic effects that need no external library, and it runs well on GNU/Linux, including older PC hardware. Inherited from mtPaint, it still edits indexed palette or 24 bit RGB images pixel by pixel, which makes it a good pixel art tool as well.

AndyPop can also open Photoshop (.psd) and GIMP (.xcf) files (import only).

- Website: <https://andypop.org>
- Changes since mtPaint: see the [`NEWS`](NEWS) file

## Installation

**Ubuntu 24.04**: download the file whose name contains `ubuntu2404` from the [Releases](../../releases) tab, then:

```
sudo apt install ./andypop_*ubuntu2404*.deb
```

**Debian testing**: download the file whose name contains `testing` (package built in December 2026; Debian testing keeps moving, so it may stop installing later), then:

```
sudo apt install ./andypop_*testing*.deb
```

The two packages are not interchangeable: they depend on different library versions.

**From source** (GTK+3, libpng and zlib are required; libjpeg, libtiff, libwebp, etc. for the matching file formats; gettext for translations):

```
sh ./configure
make
sudo make install
```

For GTK+2: `sh ./configure gtk2`. The `make-deb.sh` script (run it with `bash make-deb.sh`) builds a Debian package.

## Origin and credits

AndyPop is a fork of **mtPaint 3.50.14 / 3.51**, created by **Mark Tyler** and maintained by **Dmitry Groshev**. Many thanks to them, and to everyone listed in the program's "Credits" window: contributors, authors of the engines it reuses (Andras Horvath for aaRGB, Xiaolin Wu for quantization) and translators.

AndyPop 4.0 is developed and maintained by **V. Copovi**, with the help of **Claude** (Anthropic), an AI programming assistant, over several hundred iterations.

## License

GNU General Public License, version 3 or later. See the [`LICENSE`](LICENSE) file. The program comes with no warranty.
