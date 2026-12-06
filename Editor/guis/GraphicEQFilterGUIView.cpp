/*
    This file is part of EqualizerAPO, a system-wide equalizer.
    Copyright (C) 2015  Jonas Thedering

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with this program; if not, write to the Free Software Foundation, Inc.,
    51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
*/

#include "GraphicEQFilterGUIView.h"

#include <QPainter>
#include <QPainterPath>
#include <cmath>

#include "Editor/helpers/GUIHelper.h"
#include "GraphicEQFilterGUIScene.h"

GraphicEQFilterGUIView::GraphicEQFilterGUIView(QWidget* parent)
	: FrequencyPlotView(parent)
{
}

void GraphicEQFilterGUIView::drawBackground(QPainter* painter, const QRectF& rect)
{
	FrequencyPlotView::drawBackground(painter, rect);

	painter->setRenderHint(QPainter::Antialiasing, true);
	GraphicEQFilterGUIScene* s = qobject_cast<GraphicEQFilterGUIScene*>(scene());
	std::vector<FilterNode>& nodes = s->getNodes();
	GainIterator gainIterator(nodes);
	QPainterPath path;
	bool first = true;
#ifdef PERSONAL_APO_INLINE_EDITOR
	painter->setClipRect(s->sceneRect(), Qt::IntersectClip);
	bool active = true;
	for (auto* widget = parentWidget(); widget; widget = widget->parentWidget())
	{
		const auto state = widget->property("personalApoResponseEnabled");
		if (state.isValid()) { active = state.toBool(); break; }
	}
#else
	double lastDb = -1000;
#endif
	for (int x = rect.left() - 1; x <= rect.right() + 1; x++)
	{
		double hz = s->xToHz(x);
#ifdef PERSONAL_APO_INLINE_EDITOR
		const double db = active ? gainIterator.gainAt(hz) : 0;
		// Project the true response outside the visible range and clip only the painting.
		const double y = s->dbToY(0) + db * (s->dbToY(12) - s->dbToY(0)) / 12;
#else
		double db = gainIterator.gainAt(hz);
		double y = s->dbToY(db);
#endif
		#ifndef PERSONAL_APO_INLINE_EDITOR
		if (db == lastDb)
			y = floor(y) + 0.5;
		lastDb = db;
#endif
		if (first)
		{
			path.moveTo(x, y);
			first = false;
		}
		else
		{
			path.lineTo(x, y);
		}
	}
#ifdef PERSONAL_APO_INLINE_EDITOR
	painter->setPen(palette().color(QPalette::Accent));
#else
	bool dark = GUIHelper::isDarkMode();
	painter->setPen(dark ? Qt::white : Qt::black);
#endif
	painter->drawPath(path);
}
