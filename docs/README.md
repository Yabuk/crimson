# Site

Static files, no build step. Open `index.html`, or serve this folder.

The day slider blends 24 pictures per scene, `img/day/<scene>-NN.webp`, rendered in one run each:

```sh
blood run crimson.demo.main --release -- --scene yule --size 1600x900 --frames 26 --out day.png \
  --hours 6,6.3,6.6,7,7.6,8.3,9,10,11,12,13,14,15,15.7,16.3,16.8,17.1,17.4,17.6,17.8,18,18.1,18.25,18.6
```

Convert them to WebP at quality 74. If you change the hours, change `HOURS` in `site.js` too.

OpenMono in `fonts/` is under the SIL Open Font License, see `fonts/OFL.txt`.
