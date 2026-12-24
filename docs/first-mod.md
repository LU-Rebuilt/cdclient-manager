# Your first mod

A hat of your own, sold by an NPC of your own in Avant Gardens, as one file that others can install. You need a LEGO Universe client and LU Resource Manager, no programming.

## 1. A client to work on

Never work on your only client.

- **Packed client** (there is a folder `client/res/pack`): *File > Unpack a client*. It makes an unpacked copy with everything set, and offers to open its database
- **Unpacked client**: copy its folder, then *File > Open* and choose `res/cdclient.fdb` in the copy

The program turns the database into a `.sqlite` file. Save it in the copy's `res` folder, beside `cdclient.fdb`: then all files are found. Every change is saved at once, *Ctrl+Z* takes it back, and a backup from before your first change stays beside it.

## 2. The hat

1. *Objects & Missions*: choose *Objects* on the left and type a hat you like into the search
2. *Duplicate…*, leave *Copy the components too* checked, *OK*. The copy opens under a new number. Write that number down
3. *Form*: change its name, description and price. The copy has rows of its own, so the original stays as it was
4. Beside the icon, *New picture…* is for a picture of your own. A PNG of 128 x 128 with a clear background fits best

## 3. The NPC

1. *New NPC…*: give it a name. *Look like another NPC…* takes over the looks of one you know
2. Check *Has a shop* and leave its loot matrix at *a new list*
3. On its page, *Form*: *Add item…* below its goods, and choose your hat by name or number
4. *Where it stands > Put it into a zone…*: choose *Avant Gardens* and click on the map. The wheel makes the map larger. If a floor is above the ground, double-click something in the list that stands on that floor to take its height
5. *Put it there*

## 4. Is it right?

*Changes & Checks > Check before publishing* lists what is wrong and what you should look at. Double-click a line to go there. It only knows what your changes brought, so an empty list means nothing was found, not that the mod is good: try it.

## 5. In the game

1. *File > Export as cdclient.fdb*, over the one in the copy's `res` folder
2. Your server needs the same: *Changes & Checks > Show my changes*, then *Save for server…* for its database, and the changed zone file (the *Mods* tab lists it under *Changed in this program*)
3. Start the copy with `legouniverse.exe`, not with the launcher, which could put the original files back

## 6. For others

*Changes & Checks > Show my changes > Save as package…* makes one `.cdpackage` with the rows, the texts and the ticked files. Files you made or changed here are ticked already.

Whoever gets it opens their own database, goes to *Merge*, adds the file, *Compare*, then merges. If two mods want the same thing, the program shows both and lets them choose. The *Mods* tab lists what is in, and *Take out* removes it again completely.

A new version: change your database further and save a package with the **same name** and a higher version. Merging it replaces the old one.

## If something goes wrong

| What you see | Why |
|---|---|
| Nothing changed in the game | The client is packed, or it was started with the launcher. See step 1 |
| "The client's res folder is not known" | Choose it in the *Preview* tab of any object |
| The NPC is not there | The server does not have the zone file or the rows |
| The NPC hangs in the air or stands below the floor | *Where it stands*, open the zone, choose the place, *Move…* |
| A name shows as `Objects_…_name` | The text is missing: open `locale.xml` with *File > Load game text* and write the name again |
