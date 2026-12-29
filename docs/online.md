# Playing with friends over a service (Steam)

A player hosts as before; friends find the match in their list of friends or take an invitation. The service carries
the packets, so nobody opens a port, types an address or sees the IP address of the others, and nobody runs a server.
The rules, the server and the protocol are the same as in the own network.

The engine knows no service. A **plugin** does (`src/platform/OnlinePlugin.h`): a library in the folder `plugins`
beside the program, loaded while the game runs if the project names it. Without the plugin, or without the program of
the service, everything else works as before: the log says why, the player sees no button.

## What a project says

`project.txt`, or the editor: project page, "Playing with friends":

```text
online "steam" "480"      # the plugin, the number of the game at its service
```

The screen runes do the rest: `screen.friends()`, `screen.friend(place)`, `screen.invite_friend(place)` (nodes
"Friends", "Friend", "Invite friend", text `{friend}`). Open matches of friends stand among the "Games in the network"
and are joined the same way. Who may join is decided by the rules as always (node "Others can join").

## The plugin "steam"

The Steamworks SDK may not be passed on, so it is not part of this repository. Whoever needs Steam:

1. Downloads the SDK from <https://partner.steamgames.com/downloads/list> (this accepts the terms of Valve).
2. Unpacks it so that `third_party/steamworks/sdk/public/steam/steam_api.h` exists, or names its folder `sdk`:
   `cmake -DB3D_STEAM_SDK=PATH`. The folder is ignored by git.
3. Builds as usual. The build says "Plugin steam: built with ..."; `plugins/` then holds `steam.dll` and
   `steam_api64.dll` (Linux: `steam.so`, `libsteam_api.so`). Both files belong to the program when it is passed on.

### Trying it with 480

480 is "Spacewar", the example of Valve that developers may test with; it costs nothing and needs no own app. For a test:

- Two computers, each with Steam running and its **own account**; the two are friends at Steam.
- The same version of the game on both, with the folder `plugins`.
- Both have the game open. With 480 an invitation cannot start the game: Steam would start Spacewar instead.
- Steam shows "Spacewar" as the name of the game.

A game that is published gets a number of its own at Valve and names it in `project.txt`.

### How it works

- Hosting makes a Steam lobby for friends only. Its data say host, name, project, protocol, version and
  content of the game (docs/export.md "Versions"), players and the four numbers of the rules. It is told apart from the lobbies of all others who test with 480 by the key `engine`.
- Packets run over ISteamNetworkingMessages, through the relays of Valve only (direct connections are switched off:
  they would show the address). The host accepts only members of its lobby, a guest only its host.
- To the engine such a player has an address like any other: `relay:NUMBER` (net/Socket.h).
- `+connect_lobby NUMBER` on the command line is what Steam passes to a game it starts for an invitation.

Limits: friends only, no search among strangers. A dedicated server has no service. A project played inside the editor
does not start it. A test run starts it only with `--online PLUGIN NUMBER`.

## A plugin of your own

Implement `OnlinePlugin` in a library that exports `b3dOnlinePlugin` and put it into `plugins/NAME.dll` (`.so`).
In CMake `add_online_plugin(TARGET NAME)` does that. Names hold a-z, 0-9, `_` and `-`. `send` and `receive` are called
by the thread of a hosted server too, everything else only by the game. `kOnlinePluginVersion` changes with the
interface; a plugin of another version is not used.

## Testing without an account

`tools/test_online_plugin.cpp` is a service made of a folder: every game started with the same folder is a friend of
the others. `tools/dev.py test` runs `test_online` with it. Two whole games:

```sh
cmake --build build/Release --target online_test
export B3D_TEST_FRIENDS=/tmp/friends
B3D_TEST_PLAYER="1 Ann" $B/best3dgame --hidden --project NAME --online test 1 --realtime --ui "..." &
B3D_TEST_PLAYER="2 Ben" B3D_TEST_ACCEPT=1 $B/best3dgame --hidden --project NAME --online test 1 --realtime --ui "..."
```

Give each its own data folder. B3D_TEST_ACCEPT takes every invitation at once. The server then logs
"Ben (relay:2) joined"; a network address there means that the match was found in the own network instead.
