/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file track_builder_widget.h Types related to the track builder widgets. */

#ifndef WIDGETS_TRACK_BUILDER_WIDGET_H
#define WIDGETS_TRACK_BUILDER_WIDGET_H

/** Widgets of the #TrackBuilderWindow class. */
enum TrackBuilderWidgets : WidgetID {
	WID_TB_CAPTION, ///< Caption of the window.
	WID_TB_LEFT, ///< Bend to the left.
	WID_TB_AHEAD, ///< Go straight on.
	WID_TB_RIGHT, ///< Bend to the right.
	WID_TB_FOLLOW, ///< Follow the ground.
	WID_TB_LEVEL, ///< Stay level.
	WID_TB_DOWN, ///< Go down.
	WID_TB_UP, ///< Go up.
	WID_TB_STATUS, ///< Where we are.
	WID_TB_BUILD, ///< Build the piece that is shown.
	WID_TB_DEMOLISH, ///< Remove the last or the selected piece.
	WID_TB_PREVIOUS, ///< Go back along the track.
	WID_TB_NEXT, ///< Go forward along the track.
	WID_TB_TURN, ///< Turn around, or go to the other end.
	WID_TB_NEW, ///< Start somewhere else.
	WID_TB_LOWER, ///< Start lower.
	WID_TB_HIGHER, ///< Start higher.
};

#endif /* WIDGETS_TRACK_BUILDER_WIDGET_H */
