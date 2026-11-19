# Issue drafts (copy each into GitHub: Issues > New issue)

Labels to create once: `enhancement`, `bug`, `phase-2`, `phase-3`, `ui`. Milestone: `Phase 2.1`.

---

### 1. Select several files in the dock with click-and-hold

**Why:** I want to pick some of the staged files and drag them out together.

**Done when**
- [ ] Click and hold on empty space in the tile area draws a selection rectangle; tiles it touches become selected
- [ ] Click selects one tile, Ctrl+click toggles one
- [ ] Dragging a selected tile drags every selected file
- [ ] The tab shows "3 selected" while a selection exists
- [ ] Auto-clean removes all dragged tiles after a successful drop

Labels: `enhancement`, `phase-2`

---

### 2. Zip only the selected files (everything if nothing is selected)

**Done when**
- [ ] With a selection the button reads "Zip 3" and the zip contains only those files
- [ ] With no selection the zip contains every file in the dock
- [ ] Selection is cleared after the zip is created

Labels: `enhancement`, `phase-2`   (needs #1)

---

### 3. Show the dock only when something is in it

**Done when**
- [ ] The File Dock is no longer a slide in the deck
- [ ] It opens only while files are staged or being dragged in
- [ ] Clearing the dock returns to slide #1

Labels: `enhancement`, `phase-2`

Known consequence: Snip and the Clipboard tab live inside the dock, so they are only reachable while
at least one file is staged. Follow-up idea: give the clipboard its own slide.

---

### 4. Navigation dots become per-slide icons

**Done when**
- [ ] Icon preview approved (see the proposal image)
- [ ] File Dock, Now Playing, Control Center, Launcher, Clock each have a small line icon
- [ ] Active icon is brighter and slightly larger, others dimmed
- [ ] Icons are drawn with Direct2D geometry (no image files, no extra memory)

Labels: `enhancement`, `ui`   (blocked until the preview is approved)
