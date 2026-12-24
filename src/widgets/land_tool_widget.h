/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file land_tool_widget.h Types related to the land tool widgets. */

#ifndef WIDGETS_LAND_TOOL_WIDGET_H
#define WIDGETS_LAND_TOOL_WIDGET_H

/** Widgets of the #LandToolWindow class. */
enum LandToolWidgets : WidgetID {
	WID_LT_SHAPE, ///< Raise and lower by dragging.
	WID_LT_RAISE, ///< Raise by clicking.
	WID_LT_LOWER, ///< Lower by clicking.
	WID_LT_LEVEL, ///< Level an area.
	WID_LT_SMALLER, ///< Smaller area.
	WID_LT_SIZE, ///< Size of the area.
	WID_LT_LARGER, ///< Larger area.
	WID_LT_SMOOTH, ///< Slope the land around it as well.
	WID_LT_STATUS, ///< What it is going to do.
};

#endif /* WIDGETS_LAND_TOOL_WIDGET_H */
