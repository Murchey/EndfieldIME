// Rasterize the EndfieldIME brand-icon SVG tiles with resvg.
// Invoked by scripts/generate-brand-icons.py; not a product build step.
//
// Requires @resvg/resvg-js. The Python driver puts candidate node_modules
// directories on NODE_PATH, or set RESVG_JS_DIR to a directory containing
// node_modules/@resvg/resvg-js.
'use strict';
const fs = require('fs');
const path = require('path');

let Resvg;
try {
  ({ Resvg } = require('@resvg/resvg-js'));
} catch (err) {
  console.error('missing @resvg/resvg-js. Install it with:');
  console.error('  npm install --no-save --prefix dist/iconwork @resvg/resvg-js@2.6.2');
  console.error('or set RESVG_JS_DIR to a directory that contains node_modules/@resvg/resvg-js.');
  process.exit(2);
}

const manifestPath = process.argv[2];
const outDir = process.argv[3];
if (!manifestPath || !outDir) {
  console.error('usage: node brand-icons-render.cjs <manifest.json> <out-dir>');
  process.exit(2);
}
const manifest = JSON.parse(fs.readFileSync(manifestPath, 'utf8'));
fs.mkdirSync(outDir, { recursive: true });

for (const item of manifest.icons) {
  const resvg = new Resvg(item.svg, {
    fitTo: { mode: 'original' },
    font: {
      loadSystemFonts: true,
      fontFiles: item.fontFiles || [],
      defaultFontFamily: 'Saira',
    },
    shapeRendering: 2,
    textRendering: 1,
  });
  const png = resvg.render().asPng();
  fs.writeFileSync(path.join(outDir, item.name + '.png'), png);
}
console.log('rendered ' + manifest.icons.length + ' tiles');
