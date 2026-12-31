-- A map's effect script as the game ships it (compiled with luac 5.1 for the tests):
-- tables of emitters and STR effects, numbers, strings (one with CP949 bytes), booleans,
-- a list long enough for two SETLIST blocks.
_testmap_effect_version = 2
_testmap_emitterInfo = {
	[1] = {
		dir1 = { 0, 1, 0 },
		dir2 = { 0, 1, 0 },
		gravity = { 0, -5, 0 },
		pos = { -12.5, 3, 100.25 },
		radius = { 1, 2, 1 },
		color = { 1, 0.75, 0.5, 1 },
		rate = { 5, 15 },
		size = { 3, 8 },
		life = { 1, 5 },
		texture = "effect\\smoke2.bmp",
		speed = 0.5,
		srcmode = 10,
		destmode = 2,
		maxcount = 30,
		zenable = 1,
		billboard_off = false,
	},
	[2] = { texture = "\192\204\198\209\198\174\\leaf.bmp", speed = -1.5, rotate_angle = { 0, 90, 0 } },
}
_testmap_ez2strInfo = { [1] = { str = "bubble2.str", scale = 1.5 } }
_testmap_list = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,
	26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50,
	51, 52, 53, 54, 55, 56, 57, 58, 59, 60 }
