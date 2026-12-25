# LU Resource Manager

An editor for what is in the client of LEGO Universe: its database (CDClient) with objects, missions, items, enemies, loot, shops, skills and zones, the game text, and the files that mods bring along.

*Up to v1.0.0-beta.1 this was called CDClient Manager.*

![An enemy in the Resource Manager: its health, faction and way of fighting beside its animated model](docs/images/object-form.png)

## Getting started

1. Download it from the [releases](https://github.com/LU-Rebuilt/resource-manager/releases):
   - **Windows** 10 or newer: unpack the zip and start `resource_manager.exe`
   - **macOS** (Intel and Apple silicon): the app is not signed by a known developer, so open it the first time with a right-click and *Open*, or allow it in *System Settings > Privacy & Security*
   - **Linux**: needs Qt 6.7 or newer (Widgets, OpenGL) and glibc 2.38 from your system; else build it as below
2. *File > Open*: `cdclient.fdb` from a client's `res` folder, or a `.sqlite` made from one. Work on a copy of the client
3. For models, icons and zones, the client's files must be unpacked (*File > Unpack a client*); choose its `res` folder in the *Preview* tab of any object
4. *File > Export as cdclient.fdb* writes the file for the game

New to this? [Your first mod](docs/first-mod.md) goes through all of it once, from a hat to a package for others.

## Features

![Where an object stands, on a map of the zone](docs/images/where-it-stands.png)

![A script with its colors, and what Lua says about it](docs/images/scripts.png)

![References that lead nowhere, listed by table](docs/images/broken-references.png)

- **Objects & Missions** — One object, mission, skill, activity, zone, item set, buff, effect or precondition at a time, with its rows from the tables that describe it. Objects show their components: add or remove one, give an object its own copy of a shared one, or duplicate the whole object
  - **New NPC** — A whole minifig NPC in one step: looks and clothes (also taken over from another one), missions, shop, health, skills and scripts. A preview shows it while you choose
  - **Preview** — An object's model in 3D with its animations, and its icon, from the client's files. Minifigs with their own face, prints, hair and what they wear
  - **Animations** — What an object does when: the rows of its animation groups, each played on its model with a click, and edited in place
  - **Where it stands** — For any object: the zones it is in, how often, and where, on a map. *Put it into a zone* places it: click on the map, with the ground drawn by height; it finds the height of the ground, the scene, and what stands near. *Move* and *Take out* work for everything in a zone, the game's own things too. The changed scene goes into your package, and scenes that several mods change are joined, object by object
  - **Where from** — For any item: who drops or sells it, which mission, activity or level gives it, and how likely
  - **Chain** — For any mission: a map of the missions it needs and those that need it, with what can never be started
  - **Enemies and other things to smash** have a form: health, faction, how they fight and walk, skills with how often each is used, and drops with their chances
  - **Item sets** have a form: pieces, and the bonus for each number of them, with a minifig wearing the set
  - **Car parts and vehicles**: what each point on a part does to the car
  - **Zones** have a form: names, players, script, physics, what the summary lists and the loading pictures.
    "What is there" reads the zone's own files (`.luz` and `.lvl`) and lists the objects in it by kind, with a map.
    *Make your own zone from it* copies all its files into a folder of its own and its rows under a new number, on request without people, enemies and things to smash.
    It needs the client's `res` folder, unpacked
  - **Properties** have a form: zone, rent, what they need, the building area as a map, and the ways in
  - **Activities** have a form: players, cost, and what each score gives, with chances and coins
  - Missions and items also have a form: tasks, rewards, NPCs and what is said; or price, skills, look and set
  - Game text (names, descriptions, mission text) is edited here too, in every language of `locale.xml`
- **Pictures and icons** — A PNG, JPG, BMP, TGA or DDS becomes an icon or a texture of the game, with one undo step. *New picture…* beside the icon of an item, mission, task or item set shows it at its real size on light and dark, then makes the `.dds`, its row in Icons, and uses it; for skills and all others, right-click the icon's column in *All columns* or *Tables*. The *Preview* tab lists the textures of the model: replace one in its own size and format, or see which other models have it. *Save as PNG…* gets any of them out
- **Lists** — Ready-made lists that join the tables: items, bricks, everything that can be smashed, NPCs, vendors, what each loot matrix gives and how likely, scripts, models, physics. Most follow the views of LEGO's own database. Filter, sort, save as `.csv`; double-click opens the object
- **What is missing** — In *Lists*: models, icons and other files the client does not have, missing translations and names, shops without goods, and items that nothing gives. The original game has many of these; what is new since your edits comes first
- **Change many** — In lists and tables: multiply, add, set or replace text in one column of all rows shown or selected, such as the prices of all hats, with a preview and one undo
- **Levels** — The U-Score every level needs, as a chart and a table to edit, the steps made longer or shorter from any level on, and what players get on the way
- **Tables** — Browse, filter, sort and edit any table. Right-click a cell to go to what it refers to, choose another by name, or see what uses the row
- **What a column is** — Every table and column has an explanation: what it does in the game, its unit, what its numbers mean, and whether the game or the server reads it. It shows when you point at a column's title in *Tables*, and in *All columns* beside the value. Where nothing but the name was left to go by, it says so
- **Loot & Vendors** — Loot matrices, object loot and vendor stock, and *Try it*: smash an enemy or open a package thousands of times and see what comes out
- **Skill Editor** — The behavior tree editor, built from the [skill-editor](https://github.com/LU-Rebuilt/skill-editor) repo
- **Scripts** — The client's Lua scripts in an editor with colors, completion and *Find in all*. It says with the line what Lua 5.1, the game's version, cannot read, and warns of likely mistakes: a function the game never calls, a missing `local`, a `require` of a file that is not there. *Functions and messages* lists what the game's own scripts use, with an example of each, and *Used by* the objects and zones that name a script. *Script* on an object's page opens its script or makes a new one from a template. Saving is one undo step, and the client's own file is kept. Scripts for the server do nothing on DarkflameServer, which has its own in C++
- **Changes & Checks** — What you changed since the backup, or how two databases differ, also as SQL; SQL files can be imported, with a preview first; and references that lead nowhere
- **Merge** — Several databases (`.sqlite` or `.fdb`) beside the open one, cell by cell, and which of their changes it takes over. With the database they were all made from, it knows what each one changed and removed, shows where they conflict, and can give new numbers to different things that got the same one. The game text (`locale.xml`) goes with it. One undo step
- **Packages** — *Changes & Checks* saves your changes and the edited game text as one `.cdpackage` file, which *Merge* puts into any other CDClient. It holds the values from before too, so conflicts show even in a database with other mods in it. Models, textures, scripts and other files of the client can go with it. [package.h](src/core/package.h) describes the file: JSON, or a zip when files are in it
- **Check before publishing** — One button for everything your changes brought, and only that: references that lead nowhere, two things with one number, missing files, icons, names and translations, shops without goods, items nobody can get, missions nobody can start, broken files, textures that are not there, zones with objects that are gone
- **Unpack a client** — The game does not read files of mods as long as it is packed. *File > Unpack a client* makes an unpacked copy of it, ready for mods; the packed one stays as it is
- **Mods** — The mods in the open database and in the files of an unpacked client. *Take out* removes one completely: its rows and texts go, what it changed gets the value from before, and the files it replaced come back. What you or another mod changed since stays, and is named. *Merge* puts a newer version of a mod in place of the older one, with the same numbers. The database remembers this in a table `_mods`, which exported `.fdb` files do not have. Of several mods with one file the last counts. Only files below `res` are installed, and no programs
- **Server migration** — *Changes & Checks* also saves your changes for [DarkflameServer](https://github.com/DarkflameUniverse/DarkflameServer): an SQL file for its `migrations/cdserver` folder, written the way the server reads these files. It holds the database, not the game text; players still need the changed `cdclient.fdb`
- **Relations** and **ER Diagram** — The relations of the original database, from its own diagram, which can be added as foreign keys
- Opens `.sqlite` and `cdclient.fdb`, and exports `cdclient.fdb`
- *File > Save a copy for other tools* writes a SQLite file with its text in UTF-8 and without foreign keys, for example for the [LU SQLite Tool](https://github.com/HailStorm32/LUsqliteTool). Files from such tools open here as well
- Undo and redo for every edit (the skill editor has its own)

### How files are treated

- Edits are written to the SQLite file at once. Before that, the first time a file is opened, a copy is saved beside it as `<name>.before-edits.sqlite`. It is never overwritten
- A `.fdb` is converted to a SQLite file that you name. The `.fdb` itself is not changed; use *File > Export as cdclient.fdb*
- Text is kept in the encoding the file uses (the game's is Windows-1252) and exported as Windows-1252
- Names come from the client's `locale.xml` when it is found beside the database, in `../locale/`, or loaded from the File menu. Text edits are written to that file at once, and only the edited phrases change. The first edit makes a copy, `locale.before-edits.xml`
- *Merge* takes a database's game text from the `locale.xml` beside it or in `../locale/`, or from one you choose
- *Changes & Checks* and the SQL files cover the database, not the game text
- The form of a seller lists what it sells: add items, take them out, or give it a list of its own. *Find broken references* shows those first that are new since your changes
- *Used by*, on every object, mission, skill, buff and so on, lists each place that names it, also in lists inside a text and in the parameters of behaviors, and on request in the scripts, triggers and zones of the client
- *Merge* takes a whole list of mods at once, packages and databases together. For a database beside packages, choose what it was made from. Where they disagree you decide, one by one or by the order of the list: the later one wins. Files of the packages go into the unpacked client with the merge, if you leave that checked
- For a conflict *Merge* shows every version of the row side by side. Take one, mix them column by column, or type a value of your own. Until something is chosen the open database stays as it is, and what you decided is kept when you compare again
- When two mods gave one new number to different things, *Merge* gives one of them another. Skills and behaviors take everything along that names them: other behaviors, items, item sets, buffs, missions, and the game text. *Save files with the new numbers* does the same for scripts, triggers and zones, in a copy; `new numbers.txt` beside it lists every change and every place in a script that has such a number but may mean something else

## Building

Requires CMake 3.25+, C++20, and Qt6 (Widgets + Sql).

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
```

Dependencies fetched automatically:
- [tool-common](https://github.com/LU-Rebuilt/tool-common) — shared Qt widgets
- [lu-assets](https://github.com/LU-Rebuilt/lu-assets) — `cdclient.fdb` reading and writing
- [skill-editor](https://github.com/LU-Rebuilt/skill-editor) — the skill editor tab
- [model-tools](https://github.com/LU-Rebuilt/model-tools) — the drawing of models
- [gfx-editor](https://github.com/LU-Rebuilt/gfx-editor) — the drawing of minifigs' prints
- [nlohmann/json](https://github.com/nlohmann/json) — JSON for behavior schema

## License and credit

Copyright (C) 2026 [the LU-Rebuilt contributors](https://github.com/LU-Rebuilt). Free software under the [GNU Affero General Public License, version 3](LICENSE): use it, change it and pass it on, but keep the copyright line and the license, say what you changed, and offer the source code, also to people who only use it over a network. What you make with it is yours; the license is about the program, not about your mods.

You do not have to name us anywhere else. If you would like to:

> Made with [LU Resource Manager](https://github.com/LU-Rebuilt/resource-manager) by the LU-Rebuilt contributors

The libraries in it have licenses of their own: [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES).

LEGO and LEGO Universe are trademarks of the LEGO Group. This project is not affiliated with or endorsed by the LEGO Group, NetDevil or Gazillion Entertainment. The game's own files are not covered by this license.
