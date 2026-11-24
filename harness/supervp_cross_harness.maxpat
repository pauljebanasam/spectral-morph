{
 "patcher": {
  "fileversion": 1,
  "appversion": {
   "major": 8,
   "minor": 1,
   "revision": 1,
   "architecture": "x64",
   "modernui": 1
  },
  "classnamespace": "box",
  "rect": [
   100.0,
   100.0,
   700.0,
   620.0
  ],
  "default_fontsize": 12.0,
  "default_fontname": "Arial",
  "gridsize": [
   15.0,
   15.0
  ],
  "boxes": [
   {
    "box": {
     "id": "title",
     "maxclass": "comment",
     "numinlets": 1,
     "numoutlets": 0,
     "patching_rect": [
      20,
      15,
      600,
      22
     ],
     "text": "supervp.cross~ measurement harness",
     "fontsize": 16.0,
     "fontname": "Arial"
    }
   },
   {
    "box": {
     "id": "help",
     "maxclass": "comment",
     "numinlets": 1,
     "numoutlets": 0,
     "patching_rect": [
      20,
      42,
      640,
      75
     ],
     "text": "1. Run generate_stimuli.py first (same sample rate as Max's audio settings).\n2. Save this patch in the harness folder, next to cases.txt and harness_runner.js.\n3. Turn audio on, then click 'start'. Each case plays and records automatically.\n4. When the Max console says 'harness: done', run analyse.py.",
     "linecount": 4,
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "dsp",
     "maxclass": "message",
     "numinlets": 2,
     "numoutlets": 1,
     "patching_rect": [
      20,
      130,
      80,
      22
     ],
     "outlettype": [
      ""
     ],
     "text": ";\rdsp start",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "start",
     "maxclass": "message",
     "numinlets": 2,
     "numoutlets": 1,
     "patching_rect": [
      120,
      130,
      45,
      22
     ],
     "outlettype": [
      ""
     ],
     "text": "start",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "stop",
     "maxclass": "message",
     "numinlets": 2,
     "numoutlets": 1,
     "patching_rect": [
      175,
      130,
      40,
      22
     ],
     "outlettype": [
      ""
     ],
     "text": "stop",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "js",
     "maxclass": "newobj",
     "numinlets": 2,
     "numoutlets": 4,
     "patching_rect": [
      120,
      175,
      330,
      22
     ],
     "outlettype": [
      "",
      "",
      "",
      ""
     ],
     "text": "js harness_runner.js",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "prh",
     "maxclass": "newobj",
     "numinlets": 1,
     "numoutlets": 0,
     "patching_rect": [
      470,
      215,
      95,
      22
     ],
     "text": "print harness",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "sfp",
     "maxclass": "newobj",
     "numinlets": 2,
     "numoutlets": 3,
     "patching_rect": [
      200,
      250,
      90,
      22
     ],
     "outlettype": [
      "signal",
      "signal",
      "bang"
     ],
     "text": "sfplay~ 2",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "svp",
     "maxclass": "newobj",
     "numinlets": 4,
     "numoutlets": 3,
     "patching_rect": [
      120,
      320,
      330,
      22
     ],
     "outlettype": [
      "signal",
      "signal",
      ""
     ],
     "text": "supervp.cross~ 2 1024 0 4",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "prs",
     "maxclass": "newobj",
     "numinlets": 1,
     "numoutlets": 0,
     "patching_rect": [
      470,
      365,
      105,
      22
     ],
     "text": "print svp-info",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "rec",
     "maxclass": "newobj",
     "numinlets": 4,
     "numoutlets": 1,
     "patching_rect": [
      120,
      420,
      330,
      22
     ],
     "outlettype": [
      "signal"
     ],
     "text": "sfrecord~ 4",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "mon",
     "maxclass": "newobj",
     "numinlets": 2,
     "numoutlets": 1,
     "patching_rect": [
      500,
      420,
      60,
      22
     ],
     "outlettype": [
      "signal"
     ],
     "text": "*~ 0.2",
     "fontname": "Arial",
     "fontsize": 12.0
    }
   },
   {
    "box": {
     "id": "dac",
     "maxclass": "ezdac~",
     "numinlets": 2,
     "numoutlets": 0,
     "patching_rect": [
      500,
      460,
      45,
      45
     ]
    }
   },
   {
    "box": {
     "id": "note",
     "maxclass": "comment",
     "numinlets": 1,
     "numoutlets": 0,
     "patching_rect": [
      20,
      520,
      640,
      60
     ],
     "text": "supervp.cross~ inlets: 1-2 = left stream (L, R), 3-4 = right stream (L, R). The stimulus is mono per stream, so each stream feeds both of its inlets. Recorded file channels: 1-2 = output, 3 = left stream input, 4 = right stream input. Monitor level is low on purpose.",
     "linecount": 3,
     "fontname": "Arial",
     "fontsize": 12.0
    }
   }
  ],
  "lines": [
   {
    "patchline": {
     "source": [
      "start",
      0
     ],
     "destination": [
      "js",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "stop",
      0
     ],
     "destination": [
      "js",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "js",
      0
     ],
     "destination": [
      "svp",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "js",
      1
     ],
     "destination": [
      "sfp",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "js",
      2
     ],
     "destination": [
      "rec",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "js",
      3
     ],
     "destination": [
      "prh",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "sfp",
      2
     ],
     "destination": [
      "js",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "sfp",
      0
     ],
     "destination": [
      "svp",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "sfp",
      0
     ],
     "destination": [
      "svp",
      1
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "sfp",
      1
     ],
     "destination": [
      "svp",
      2
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "sfp",
      1
     ],
     "destination": [
      "svp",
      3
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "svp",
      2
     ],
     "destination": [
      "js",
      1
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "svp",
      2
     ],
     "destination": [
      "prs",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "svp",
      0
     ],
     "destination": [
      "rec",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "svp",
      1
     ],
     "destination": [
      "rec",
      1
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "sfp",
      0
     ],
     "destination": [
      "rec",
      2
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "sfp",
      1
     ],
     "destination": [
      "rec",
      3
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "svp",
      0
     ],
     "destination": [
      "mon",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "mon",
      0
     ],
     "destination": [
      "dac",
      0
     ]
    }
   },
   {
    "patchline": {
     "source": [
      "mon",
      0
     ],
     "destination": [
      "dac",
      1
     ]
    }
   }
  ]
 }
}