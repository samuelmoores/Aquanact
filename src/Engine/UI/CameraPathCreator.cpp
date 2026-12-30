#include "Engine/UI/CameraPathCreator.h"

#include <algorithm>
#include <cmath>

void CameraPathCreator::Clear()
{
	m_data.points.clear();
	m_selectedPoint = -1;
	m_selectedPart = SelectedPart::Camera;
	m_moveEntirePathGizmo = false;
}

void CameraPathCreator::AddPoint(
	const glm::vec3& position)
{
	if (!std::isfinite(position.x) ||
		!std::isfinite(position.y) ||
		!std::isfinite(position.z))
	{
		return;
	}
	if (!m_data.points.empty())
	{
		const glm::vec3 delta = position - m_data.points.back().position;
		if (glm::dot(delta, delta) <= 1e-8f)
		{
			return;
		}
	}

	CameraPathPoint point;
	point.name = "Point " + std::to_string(m_data.points.size() + 1);
	while (std::any_of(m_data.points.begin(), m_data.points.end(), [&point](const CameraPathPoint& existing)
		{ return existing.name == point.name; }))
		point.name += " 2";
	point.position = position;
	point.triggerPosition = position;
	point.timeSeconds = m_data.points.empty() ? 0.0f : m_data.points.back().timeSeconds + 1.0f;
	m_data.points.push_back(point);
	m_selectedPoint = static_cast<int>(m_data.points.size()) - 1;
	m_moveEntirePathGizmo = false;
}

bool CameraPathCreator::RemovePoint(std::size_t index)
{
	// Reject invalid indices before changing either the path or selection.
	if (index >= m_data.points.size())
	{
		return false;
	}

	// std::vector::erase expects an iterator, so convert the index to one.
	m_data.points.erase(m_data.points.begin() + index);

	if (m_data.points.empty())
	{
		// No points remain, so no point can be selected.
		m_selectedPoint = -1;
	}
	else if (m_selectedPoint == static_cast<int>(index))
	{
		// The selected point was deleted. Select the next point, or the previous
		// final point when the deleted point was at the end.
		m_selectedPoint = static_cast<int>(std::min(index, m_data.points.size() - 1));
	}
	else if (m_selectedPoint > static_cast<int>(index))
	{
		// Removing an earlier point shifts the selected point one position left.
		--m_selectedPoint;
	}

	return true;
}

bool CameraPathCreator::RenamePoint(std::size_t index, const std::string& name)
{
	if (index >= m_data.points.size() || name.find_first_not_of(" \t") == std::string::npos)
		return false;
	for (std::size_t candidate = 0; candidate < m_data.points.size(); ++candidate)
		if (candidate != index && m_data.points[candidate].name == name)
			return false;
	m_data.points[index].name = name;
	return true;
}

void CameraPathCreator::SelectPoint(int index)
{
	if (index < 0 || index >= static_cast<int>(m_data.points.size()))
	{
		m_selectedPoint = -1;
		return;
	}

	m_selectedPoint = index;
	m_selectedPart = SelectedPart::Camera;
	m_moveEntirePathGizmo = false;
}

void CameraPathCreator::TranslateAll(const glm::vec3& delta)
{
	if (!std::isfinite(delta.x) || !std::isfinite(delta.y) || !std::isfinite(delta.z)) return;
	for (CameraPathPoint& point : m_data.points)
	{
		point.position += delta;
		point.triggerPosition += delta;
	}
}
