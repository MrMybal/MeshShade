# MeshShade manual sources

Use Node.js 22 or newer. The lockfile pins the dependencies and the official CyDoc archive in `vendor/`.

```sh
npm ci --prefix .CyDocBuild
npm --prefix .CyDocBuild run build
npm --prefix .CyDocBuild run check
```

Both CyDoc commands write to `Documentation/`. Edit the English and French Markdown under `manual/`, keeping the page, heading and media IDs aligned. Advance `revision` and `sourceRevision` together when the matching technical content and translation are ready.

Open `Documentation/Documentation.html` in a browser to verify the offline reader. The Windows editor opens its contextual route through **File → Documentation** or **F1**.
