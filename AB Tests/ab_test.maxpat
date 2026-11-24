{
	"patcher" : 	{
		"fileversion" : 1,
		"appversion" : 		{
			"major" : 8,
			"minor" : 1,
			"revision" : 1,
			"architecture" : "x64",
			"modernui" : 1
		}
,
		"classnamespace" : "box",
		"rect" : [ 100.0, 100.0, 760.0, 640.0 ],
		"default_fontsize" : 12.0,
		"default_fontname" : "Arial",
		"gridsize" : [ 15.0, 15.0 ],
		"boxes" : [ 			{
				"box" : 				{
					"id" : "title",
					"maxclass" : "comment",
					"numinlets" : 1,
					"numoutlets" : 0,
					"patching_rect" : [ 20, 15, 640, 22 ],
					"text" : "A/B test: supervp.cross~ side",
					"fontsize" : 16.0,
					"fontname" : "Arial"
				}

			}
, 			{
				"box" : 				{
					"id" : "help",
					"maxclass" : "comment",
					"numinlets" : 1,
					"numoutlets" : 0,
					"patching_rect" : [ 20, 42, 700, 90 ],
					"text" : "1. Run: python3 ab_render.py prepare   (writes raw/ab_input.wav and the engine side)\n2. Set Max's audio sample rate to the rate that step printed.\n3. Turn audio on, then click 'start'. Each preset plays once and is recorded automatically.\n4. When the console says 'ab: done', run: python3 ab_render.py collect\nThis patch must stay in the 'AB Tests' folder, next to ab_presets.txt and ab_runner.js.",
					"linecount" : 5,
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "dsp",
					"maxclass" : "message",
					"numinlets" : 2,
					"numoutlets" : 1,
					"patching_rect" : [ 20, 145, 80, 22 ],
					"outlettype" : [ "" ],
					"text" : ";\rdsp start",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "start",
					"maxclass" : "message",
					"numinlets" : 2,
					"numoutlets" : 1,
					"patching_rect" : [ 120, 145, 45, 22 ],
					"outlettype" : [ "" ],
					"text" : "start",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "stop",
					"maxclass" : "message",
					"numinlets" : 2,
					"numoutlets" : 1,
					"patching_rect" : [ 175, 145, 40, 22 ],
					"outlettype" : [ "" ],
					"text" : "stop",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "js",
					"maxclass" : "newobj",
					"numinlets" : 2,
					"numoutlets" : 4,
					"patching_rect" : [ 120, 190, 300, 22 ],
					"outlettype" : [ "", "", "", "" ],
					"text" : "js ab_runner.js",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "prab",
					"maxclass" : "newobj",
					"numinlets" : 1,
					"numoutlets" : 0,
					"patching_rect" : [ 470, 230, 70, 22 ],
					"text" : "print ab",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "sfp",
					"maxclass" : "newobj",
					"numinlets" : 2,
					"numoutlets" : 5,
					"patching_rect" : [ 200, 265, 200, 22 ],
					"outlettype" : [ "signal", "signal", "signal", "signal", "bang" ],
					"text" : "sfplay~ 4",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "svp",
					"maxclass" : "newobj",
					"numinlets" : 4,
					"numoutlets" : 3,
					"patching_rect" : [ 120, 335, 330, 22 ],
					"outlettype" : [ "signal", "signal", "" ],
					"text" : "supervp.cross~ 2 1024 0 4",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "prs",
					"maxclass" : "newobj",
					"numinlets" : 1,
					"numoutlets" : 0,
					"patching_rect" : [ 470, 380, 105, 22 ],
					"text" : "print svp-info",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "rec",
					"maxclass" : "newobj",
					"numinlets" : 4,
					"numoutlets" : 1,
					"patching_rect" : [ 120, 435, 330, 22 ],
					"outlettype" : [ "signal" ],
					"text" : "sfrecord~ 4",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "mon",
					"maxclass" : "newobj",
					"numinlets" : 2,
					"numoutlets" : 1,
					"patching_rect" : [ 500, 480, 60, 22 ],
					"outlettype" : [ "signal" ],
					"text" : "*~ 0.2",
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
, 			{
				"box" : 				{
					"id" : "dac",
					"maxclass" : "ezdac~",
					"numinlets" : 2,
					"numoutlets" : 0,
					"patching_rect" : [ 500, 520, 45, 45 ]
				}

			}
, 			{
				"box" : 				{
					"id" : "note",
					"maxclass" : "comment",
					"numinlets" : 1,
					"numoutlets" : 0,
					"patching_rect" : [ 20, 480, 450, 90 ],
					"text" : "raw/ab_input.wav holds both streams sample-locked: ch 1-2 = Sound1 L/R (left stream, supervp.cross~ inlets 1-2), ch 3-4 = Sound2 L/R (right stream, inlets 3-4). Each recording is 4 channels: 1-2 = output L/R, 3 = Sound1 L, 4 = Sound2 L. ab_render.py uses channel 3 to remove the recording lead-in so both sides share one timeline. Monitor level is low on purpose.",
					"linecount" : 6,
					"fontname" : "Arial",
					"fontsize" : 12.0
				}

			}
 ],
		"lines" : [ 			{
				"patchline" : 				{
					"source" : [ "start", 0 ],
					"destination" : [ "js", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "stop", 0 ],
					"destination" : [ "js", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "js", 0 ],
					"destination" : [ "svp", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "js", 1 ],
					"destination" : [ "sfp", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "js", 2 ],
					"destination" : [ "rec", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "js", 3 ],
					"destination" : [ "prab", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "sfp", 4 ],
					"destination" : [ "js", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "sfp", 0 ],
					"destination" : [ "svp", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "sfp", 1 ],
					"destination" : [ "svp", 1 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "sfp", 2 ],
					"destination" : [ "svp", 2 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "sfp", 3 ],
					"destination" : [ "svp", 3 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "svp", 2 ],
					"destination" : [ "js", 1 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "svp", 2 ],
					"destination" : [ "prs", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "svp", 0 ],
					"destination" : [ "rec", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "svp", 1 ],
					"destination" : [ "rec", 1 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "sfp", 0 ],
					"destination" : [ "rec", 2 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "sfp", 2 ],
					"destination" : [ "rec", 3 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "svp", 0 ],
					"destination" : [ "mon", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "mon", 0 ],
					"destination" : [ "dac", 0 ]
				}

			}
, 			{
				"patchline" : 				{
					"source" : [ "mon", 0 ],
					"destination" : [ "dac", 1 ]
				}

			}
 ]
	}

}
